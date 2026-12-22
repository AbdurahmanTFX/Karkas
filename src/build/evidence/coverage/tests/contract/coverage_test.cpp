// Which test runs what (docs/adr/0095): where it belongs, which tests a change asks for, which parts failing tests point at.
#include <doctest/doctest.h>

#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/test/code_project.hpp"

using namespace kk;
using namespace kk::build;
using base::contains;

namespace {

// Three blocks, two of them in a group; text is shared by all.
struct Three {
  test::CodeProject project{{{"lib/block.ksl", "@block lib\npurpose the library\nkind    group\n"},
                             {"lib/ring/block.ksl", "@block lib.ring\npurpose rings\nkind    leaf\nthread  any\nfn      push(n) -> int\nuse     text\npart    put ring.cpp ring.hpp\npart    take take.cpp\n"},
                             {"lib/ring/api/ring.hpp", "#pragma once\nint push(int n);\nint pop(int n);\n"},
                             {"lib/ring/impl/ring.cpp", "#include \"ring.hpp\"\nint slot(int n) {\n  n += 1;\n  n += 2;\n  n += 3;\n  return n;\n}\nint push(int n) {\n  return slot(n);\n}\n"},
                             {"lib/ring/impl/take.cpp", "#include \"ring.hpp\"\nint pop(int n) {\n  n -= 1;\n  n -= 2;\n  return n;\n}\n"},
                             {"lib/file/block.ksl", "@block lib.file\npurpose files\nkind    leaf\nthread  any\nfn      load(n) -> int\n"},
                             {"lib/file/api/file.hpp", "#pragma once\nint load(int n);\n"},
                             {"lib/file/impl/file.cpp", "#include \"file.hpp\"\nint load(int n) {\n  n *= 2;\n  n *= 3;\n  return n;\n}\n"},
                             {"text/block.ksl", "@block text\npurpose words\nkind    shared\nthread  any\nfn      width(n) -> int\n"},
                             {"text/api/text.hpp", "#pragma once\nint width(int n);\n"},
                             {"text/impl/text.cpp", "#include \"text.hpp\"\nint width(int n) {\n  n += 7;\n  n += 8;\n  return n;\n}\n"},
                             {"app/block.ksl", "@block app\npurpose the program\nkind    leaf\nthread  any\nfn      go(n) -> int\n"},
                             {"app/api/app.hpp", "#pragma once\nint go(int n);\n"},
                             {"app/impl/app.cpp", "#include \"app.hpp\"\nint go(int n) {\n  n += 1;\n  n += 2;\n  return n;\n}\n"}}};
  project::Schema schema = project.schema();
  analysis::UnitGraph graph = project.units();
};

const std::string kRing = "blocks/lib/ring/impl/ring.cpp", kTake = "blocks/lib/ring/impl/take.cpp", kFile = "blocks/lib/file/impl/file.cpp", kText = "blocks/text/impl/text.cpp",
                  kApp = "blocks/app/impl/app.cpp";

TestRan ran(RanLines lines, bool passed = true) {
  TestRan r;
  r.passed = passed;
  r.lines = std::move(lines);
  return r;
}

const RanLines kPush = {{kRing, {2, 3, 4, 5, 6, 7, 8, 9, 10}}}, kPop = {{kTake, {2, 3, 4, 5, 6}}}, kLoad = {{kFile, {2, 3, 4, 5, 6}}}, kWidth = {{kText, {2, 3, 4, 5, 6}}}, kGo = {{kApp, {2, 3, 4, 5, 6}}};

RanLines both(RanLines a, const RanLines& b) {
  for (const auto& [f, l] : b) a[f].insert(a[f].end(), l.begin(), l.end());
  return a;
}

// The answers of the tests as they are written down here.
class Scripted final : public IRig {
 public:
  Scripted(const Three& t, std::vector<std::pair<std::string, TestRan>> all) : tree_(t.project.path()), all_(std::move(all)) {}
  [[nodiscard]] std::filesystem::path tree() const override { return tree_; }
  Result<void> sync() override { return {}; }
  Result<BuildResult> build(const std::vector<std::string>& = {}) override {
    ++builds;
    BuildResult b;
    b.ok = builds_well;
    b.summary = builds_well ? "" : "a.cpp:1: error: no";
    return b;
  }
  Result<std::vector<std::string>> tests() override {
    std::vector<std::string> names;
    for (const auto& [name, _] : all_) names.push_back(name);
    return names;
  }
  Result<TestRan> run(const std::string& test, bool, std::chrono::seconds) override {
    for (const auto& [name, r] : all_) {
      if (name != test) continue;
      asked.push_back(name);
      return r;
    }
    return fail("evidence", "no test");
  }
  int builds = 0;
  bool builds_well = true;
  std::vector<std::string> asked;

 private:
  std::filesystem::path tree_;
  std::vector<std::pair<std::string, TestRan>> all_;
};

std::vector<std::pair<std::string, TestRan>> six() {
  return {{"push", ran(kPush)}, {"pop", ran(kPop, false)}, {"round", ran(both(kPush, kPop), false)}, {"load", ran(both(kLoad, kWidth))}, {"both", ran(both(kPush, both(kLoad, kWidth)))}, {"go", ran(both(kGo, kPush))}};
}

TestMap measured(const Three& t, std::vector<std::pair<std::string, TestRan>> all = six()) {
  Scripted rig(t, std::move(all));
  auto m = measure_tests(rig, t.graph, {});
  REQUIRE_MESSAGE(m, (m ? "" : m.error().str()));
  return *m;
}

std::string home(const Three& t, const TestMap& m, const std::string& test) {
  const auto* x = m.find(test);
  REQUIRE(x != nullptr);
  return home_of(t.schema, *x, 3);
}

std::vector<std::pair<std::string, TestRan>> passing() {
  auto all = six();
  std::erase_if(all, [](const auto& x) { return !x.second.passed; });
  return all;  // push, load, both, go
}

std::vector<std::string> now_outdated(const Three& t, const TestMap& m) { return outdated(m, t.project.units(), t.project.path()); }

}  // namespace

TEST_CASE("coverage: a test belongs to the smallest block that holds what it runs") {
  const Three t;
  const auto m = measured(t);
  REQUIRE(m.tests.size() == 6);
  CHECK(home(t, m, "push") == "lib.ring");
  CHECK(home(t, m, "pop") == "lib.ring");
  CHECK(home(t, m, "load") == "lib.file");  // what everybody uses does not pull it up
  CHECK(home(t, m, "both") == "lib");
  CHECK(home(t, m, "go").empty());          // two blocks with nothing above them: the project
  const auto only = measured(t, {{"width", ran(kWidth)}, {"touch", ran({{kFile, {2, 3, 4, 5, 6}}, {kApp, {2, 3}}})}, {"none", ran({})}});
  CHECK(home(t, only, "width") == "text");
  CHECK(home(t, only, "touch") == "lib.file");  // two lines of app are too few to count
  CHECK(home(t, only, "none").empty());
}

TEST_CASE("coverage: a test runs functions, each with the lines it ran") {
  const Three t;
  const auto m = measured(t);
  const auto* push = m.find("push");
  REQUIRE(push->units.size() == 2);
  CHECK(push->units[0].unit == "push");
  CHECK(push->units[0].lines == 3);
  CHECK(push->units[1].unit == "slot");
  CHECK(push->units[1].lines == 6);
  CHECK(push->passed);
  CHECK_FALSE(m.find("pop")->passed);
}

TEST_CASE("coverage: a test that failed is asked again, one whose code stayed is not") {
  const Three t;
  CHECK(now_outdated(t, measured(t)) == std::vector<std::string>{"pop", "round"});
  CHECK(now_outdated(t, measured(t, passing())).empty());
}

TEST_CASE("coverage: after a change the tests that ran the changed code are asked again") {
  Three t;
  const auto m = measured(t, passing());
  t.project.edit("lib/file/impl/file.cpp", "n *= 3;", "n *= 4;");
  t.project.edit("app/impl/app.cpp", "  n += 1;\n", "  n += 1;  // the first\n");  // a comment
  CHECK(now_outdated(t, m) == std::vector<std::string>{"load", "both"});
  t.project.edit("lib/ring/impl/ring.cpp", "slot(int n)", "place(int n)");
  t.project.edit("lib/ring/impl/ring.cpp", "slot(n)", "place(n)");
  CHECK(now_outdated(t, m).size() == 4);  // a function that is gone
}

TEST_CASE("coverage: a test whose own file changed is asked again") {
  Three t;
  t.project.set("lib/ring/tests/contract/ring_test.cpp", "TEST_CASE(\"push\") { CHECK(push(1) == 7); }\n");
  const auto m = measured(t, {{"push", ran(both(kPush, {{"blocks/lib/ring/tests/contract/ring_test.cpp", {1}}}))}, {"load", ran(kLoad)}});
  CHECK(now_outdated(t, m).empty());
  t.project.edit("lib/ring/tests/contract/ring_test.cpp", "== 7", "== 8");
  CHECK(now_outdated(t, m) == std::vector<std::string>{"push"});
}

TEST_CASE("coverage: measured again, only what changed runs, and new tests") {
  Three t;
  auto all = passing();
  const auto m = measured(t, all);
  t.project.edit("lib/file/impl/file.cpp", "n *= 3;", "n *= 4;");
  all.erase(all.begin());  // push is gone
  all.emplace_back("fresh", ran(kPop));
  Scripted rig(t, all);
  MeasureOptions o;
  o.before = &m;
  int told = 0;
  o.on_progress = [&](std::size_t done, std::size_t of, const std::function<TestMap()>& so_far) {
    ++told;
    CHECK(of == 3);
    CHECK(so_far().tests.size() == 1 + done);  // go is still known
  };
  const auto again = measure_tests(rig, t.project.units(), o);
  REQUIRE(again);
  CHECK(rig.asked == std::vector<std::string>{"load", "both", "fresh"});
  CHECK(told == 3);
  CHECK(again->find("push") == nullptr);
  CHECK(again->find("go") != nullptr);
  CHECK(now_outdated(t, *again).empty());
}

TEST_CASE("coverage: a build that fails is told, the tests are not run") {
  const Three t;
  Scripted rig(t, six());
  rig.builds_well = false;
  const auto m = measure_tests(rig, t.graph, {});
  REQUIRE_FALSE(m);
  CHECK(contains(m.error().message, "a.cpp:1: error: no"));
  CHECK(rig.asked.empty());
}

TEST_CASE("coverage: parts that failing tests run are suspected, those that passing tests run too less") {
  const Three t;
  const auto a = guarantees::assemble(t.schema, t.graph);
  const auto s = suspects(measured(t), a);
  REQUIRE(s.size() >= 2);
  // take: 2 of 2 failing tests, no passing one: 2/sqrt(2*2)
  CHECK(s[0].part == "lib.ring:take");
  CHECK(s[0].score == doctest::Approx(1.0));
  CHECK(s[0].failed == 2);
  CHECK(s[0].passed == 0);
  CHECK(s[0].units == std::vector<std::string>{"pop"});
  // put: 1 of 2 failing, 3 passing (push, both, go): 1/sqrt(2*4)
  CHECK(s[1].part == "lib.ring:put");
  CHECK(s[1].score == doctest::Approx(0.35355).epsilon(0.001));
  CHECK(s.size() == 2);  // what no failing test runs is not suspected
  CHECK(suspects(measured(t, {{"push", ran(kPush)}}), a).empty());
}

TEST_CASE("coverage: kept in a file and read again") {
  const Three t;
  const auto m = measured(t);
  const auto file = t.project.path() / "map.json";
  REQUIRE(save_tests(file, m));
  const auto back = load_tests(file);
  REQUIRE(back);
  REQUIRE(back->tests.size() == 6);
  CHECK(back->find("pop")->units == m.find("pop")->units);
  CHECK_FALSE(back->find("pop")->passed);
  CHECK(now_outdated(t, *back) == now_outdated(t, m));
  const auto none = load_tests(t.project.path() / "none.json");
  REQUIRE(none);
  CHECK(none->tests.empty());
  test::write(file, "{ no json");
  CHECK_FALSE(load_tests(file));
}

TEST_CASE("coverage: told in a few lines") {
  const Three t;
  const auto a = guarantees::assemble(t.schema, t.graph);
  const auto text = to_text(measured(t), a, 3);
  INFO(text);
  CHECK(contains(text, "6 tests, 2 fail"));
  CHECK(contains(text, "lib.ring 3"));  // push, pop, round belong to it
  CHECK_FALSE(contains(text, "no test runs"));
  const auto less = to_text(measured(t, {{"push", ran(kPush)}}), a, 3);
  INFO(less);
  CHECK(contains(less, "no test runs: app, lib.file, lib.ring:take, text"));
}
