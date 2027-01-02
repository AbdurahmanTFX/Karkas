// The smallest part of a change that makes a test fail (docs/adr/0095).
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/build/shrink.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::build;
using base::contains;

namespace fs = std::filesystem;

namespace {

using Set = std::vector<std::size_t>;

bool holds(const Set& s, std::size_t x) { return std::ranges::find(s, x) != s.end(); }

}  // namespace

TEST_CASE("shrink: of eight changes only two together make it fail") {
  std::set<Set> tried;
  int calls = 0;
  const auto r = shrink(8, [&](const Set& s) -> Result<Trial> {
    ++calls;
    CHECK(tried.insert(s).second);  // no set is tried twice
    return holds(s, 1) && holds(s, 4) ? Trial::Fails : Trial::Passes;
  });
  REQUIRE(r);
  CHECK(r->smallest == Set{1, 4});
  CHECK(r->problem.empty());
  CHECK(r->runs == calls);
  CHECK(calls <= 30);
}

TEST_CASE("shrink: one change, and changes that do not build alone") {
  const auto one = shrink(6, [](const Set& s) -> Result<Trial> { return holds(s, 3) ? Trial::Fails : Trial::Passes; });
  CHECK(one->smallest == Set{3});
  // 2 needs 0 to build
  const auto pair = shrink(5, [](const Set& s) -> Result<Trial> {
    if (holds(s, 2) && !holds(s, 0)) return Trial::Unknown;
    return holds(s, 2) ? Trial::Fails : Trial::Passes;
  });
  CHECK(pair->smallest == Set{0, 2});
  CHECK(shrink(1, [](const Set& s) -> Result<Trial> { return s.empty() ? Trial::Passes : Trial::Fails; })->smallest == Set{0});
}

TEST_CASE("shrink: a test that passes, or fails without the change, says nothing about it") {
  const auto passes = shrink(4, [](const Set&) -> Result<Trial> { return Trial::Passes; });
  REQUIRE(passes);
  CHECK(contains(passes->problem, "passes"));
  CHECK(passes->runs == 1);
  const auto before = shrink(4, [](const Set&) -> Result<Trial> { return Trial::Fails; });
  REQUIRE(before);
  CHECK(contains(before->problem, "without"));
  CHECK(before->smallest.empty());
  CHECK_FALSE(shrink(4, [](const Set&) -> Result<Trial> { return fail("x", "the tool is gone"); }));
}

namespace {

// Two blocks: app calls ring. The test passes when push(1) + 1 is what app expects.
struct Repo {
  Repo()
      : project({{"words.ksl", test::words_ksl("type table\n")},
                 {"ring/block.ksl", "@block ring\npurpose rings\nkind    leaf\nthread  any\nfn      push(n) -> int\npart    ring ring.cpp ring.hpp\ngive    ring.G1 builds(table) ev=push\n"},
                 {"ring/api/ring.hpp", "#pragma once\nint push(int n);\n"},
                 {"ring/impl/ring.cpp", "#include \"ring.hpp\"\nint push(int n) {\n  return n + 1;\n}\n\nint pop(int n) {\n  return n - 1;\n}\n"},
                 {"app/block.ksl", "@block app\npurpose the program\nkind    entry\nthread  main\ncall    ring:push\npart    app app.cpp\nneed    app.A1 builds(table)\n"},
                 {"app/impl/app.cpp", "#include \"ring.hpp\"\n\nint main() {\n  return push(1) == 2 ? 0 : 1;\n}\n"}}) {
    test::write(project.path() / "old.txt", "one\ntwo\n");
    git({"init", "-q", "-b", "main"});
    git({"add", "-A"});
    git({"commit", "-q", "-m", "first"});
  }
  void git(std::vector<std::string> args) const {
    std::vector<std::string> argv = {"git", "-c", "user.name=o", "-c", "user.email=o@t", "-c", "commit.gpgsign=false"};
    argv.insert(argv.end(), args.begin(), args.end());
    base::RunOptions o;
    o.argv = std::move(argv);
    o.cwd = project.path();
    o.timeout = std::chrono::seconds(60);
    const auto r = base::run(o);
    REQUIRE(r);
    REQUIRE_MESSAGE(r->ok(), r->output);
  }
  [[nodiscard]] Change change(const std::string& rev = "HEAD") const {
    auto c = change_since(project.path(), rev);
    REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
    return *c;
  }
  test::CodeProject project;
};

std::vector<std::string> shown(const Change& c) {
  std::vector<std::string> out;
  for (const auto& p : c.pieces) out.push_back(p.shown);
  return out;
}

}  // namespace

TEST_CASE("shrink: the pieces of a change, and the files with some of them") {
  Repo r;
  CHECK(r.change().pieces.empty());
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  r.project.edit("ring/impl/ring.cpp", "return n - 1;\n}\n", "return n - 1;\n}\nint more() { return 3; }");  // no newline at the end
  fs::remove(r.project.path() / "old.txt");
  test::write(r.project.path() / "new.txt", "three\n");
  const auto c = r.change();
  CHECK(shown(c) == std::vector<std::string>{"blocks/ring/impl/ring.cpp:3 -1 +1", "blocks/ring/impl/ring.cpp:9 +1", "new.txt: new", "old.txt: gone"});
  const std::string ring = "blocks/ring/impl/ring.cpp";
  CHECK(text_with(c, ring, {0, 1, 2, 3}) == test::read(r.project.path() / ring));
  CHECK(text_with(c, ring, {}) == "#include \"ring.hpp\"\nint push(int n) {\n  return n + 1;\n}\n\nint pop(int n) {\n  return n - 1;\n}\n");
  CHECK(contains(*text_with(c, ring, {1}), "n + 1;"));
  CHECK(contains(*text_with(c, ring, {1}), "int more()"));
  CHECK_FALSE(text_with(c, "new.txt", {0}).has_value());
  CHECK(text_with(c, "new.txt", {2}) == "three\n");
  CHECK_FALSE(text_with(c, "old.txt", {3}).has_value());
  CHECK(text_with(c, "old.txt", {}) == "one\ntwo\n");
  r.git({"config", "core.fsmonitor", "/nonexistent/hook"});  // a word of git for its user, which is no name (T-0045)
  CHECK(shown(r.change()) == shown(c));
  CHECK_FALSE(change_since(r.project.path(), "no-such-revision"));
  CHECK_FALSE(change_since(r.project.path(), "--output=x"));
}

namespace {

// Builds when "broken" stands nowhere; the test "sum" passes when ring and app agree.
class Agree final : public IRig {
 public:
  explicit Agree(const Repo& r) : dir_("agree") { test::copy_tree(r.project.path(), dir_.path()); }
  [[nodiscard]] fs::path tree() const override { return dir_.path(); }
  Result<void> sync() override { return {}; }
  Result<BuildResult> build(const std::vector<std::string>& = {}) override {
    BuildResult b;
    b.ok = !contains(ring() + app(), "broken");
    return b;
  }
  Result<std::vector<std::string>> tests() override {
    if (!unloaded.empty() && contains(app(), unloaded) && !contains(ring(), unloaded)) return fail("evidence", "app.cpp cannot be loaded");
    return std::vector<std::string>{"sum"};
  }
  Result<TestRan> run(const std::string&, bool, std::chrono::seconds) override {
    ++runs;
    if (!needs.empty() && !fs::exists(dir_ / needs)) ++without;
    TestRan t;
    // ring moved by one and app expects the old one, or the other way round
    t.passed = contains(ring(), "n + 1") == contains(app(), "== 2");
    if (unstable && runs % 2 == 0) t.passed = !t.passed;
    return t;
  }
  int runs = 0, without = 0;
  bool unstable = false;
  std::string needs;  // a file that has to be there in every run
  std::string unloaded;  // app names it, ring has to have it: without that there are no tests at all

 private:
  [[nodiscard]] std::string ring() const { return test::read(dir_ / "blocks/ring/impl/ring.cpp"); }
  [[nodiscard]] std::string app() const { return test::read(dir_ / "blocks/app/impl/app.cpp"); }
  test::TempDir dir_;
};

struct Now {
  explicit Now(const Repo& r) : schema(r.project.schema()), graph(r.project.units()), a(guarantees::assemble(schema, graph)) {}
  project::Schema schema;
  analysis::UnitGraph graph;
  guarantees::Assembly a;
};

}  // namespace

TEST_CASE("shrink: of a change of the project what breaks the test, by the part it stands in") {
  Repo r;
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  r.project.edit("ring/impl/ring.cpp", "return n - 1;", "return n - 2;");
  test::write(r.project.path() / "new.txt", "three\n");
  const Now now(r);
  Agree rig(r);
  const auto c = smallest_failing_change(rig, now.a, r.change(), "sum");
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  CHECK(c->problem.empty());
  REQUIRE(c->pieces.size() == 1);
  CHECK(c->pieces[0].shown == "blocks/ring/impl/ring.cpp:3 -1 +1");
  CHECK(c->parts == std::vector<std::string>{"ring:ring"});
  CHECK(contains(to_text(*c), "ring:ring"));
  // The copy holds the whole change again.
  CHECK(contains(test::read(rig.tree() / "blocks/ring/impl/ring.cpp"), "n - 2"));
}

TEST_CASE("shrink: two blocks that break it only together, and the contract between them") {
  Repo r;
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;\n  // broken without the app");
  r.project.edit("ring/impl/ring.cpp", "\n  // broken without the app", "");
  r.git({"commit", "-q", "-a", "-m", "ring moves"});
  r.project.edit("app/impl/app.cpp", "== 2", "== 3");
  r.git({"commit", "-q", "-a", "-m", "app follows"});
  // Now both agree again; the two commits before are taken back in part: ring is right with app only.
  const Now now(r);
  Agree rig(r);
  const auto both = smallest_failing_change(rig, now.a, r.change("HEAD~2"), "sum");
  REQUIRE(both);
  CHECK(contains(both->problem, "passes"));

  const std::vector<std::string> contract = contracts_between(now.a, {"app:app", "ring:ring"});
  REQUIRE(contract.size() == 1);
  CHECK(contains(contract[0], "app:app relies on ring:ring.G1 builds(table)"));
  CHECK(contracts_between(now.a, {"ring:ring"}).empty());
}

TEST_CASE("shrink: half of a change that cannot be loaded says nothing, the search goes on") {
  Repo r;
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  r.project.edit("ring/impl/ring.cpp", "return n - 1;", "return n - 1;  // tail");
  r.project.edit("app/impl/app.cpp", "== 2", "== 2 /* tail */");
  const Now now(r);
  Agree rig(r);
  rig.unloaded = "tail";
  const auto c = smallest_failing_change(rig, now.a, r.change(), "sum");
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  REQUIRE(c->pieces.size() == 1);
  CHECK(c->pieces[0].shown == "blocks/ring/impl/ring.cpp:3 -1 +1");
  // With the whole change, or without any of it, it is the answer.
  Agree never(r);
  never.unloaded = "== 2";
  const auto none = smallest_failing_change(never, now.a, r.change(), "sum");
  REQUIRE_FALSE(none);
  CHECK(contains(none.error().message, "cannot be loaded"));
}

#ifndef _WIN32
TEST_CASE("shrink: files outside of the copy, where only a link leads, stay as they are") {
  Repo r;
  const test::TempDir elsewhere("elsewhere");
  const auto data = r.project.path() / "test_data";
  test::write(data / "a.txt", "old\n");
  test::write(data / "b.txt", "old\n");
  r.git({"add", "-A"});
  r.git({"commit", "-q", "-m", "data"});
  // The folder moved out of the project, a link stands in its place.
  fs::remove_all(data);
  test::write(elsewhere / "a.txt", "new\n");
  fs::create_directory_symlink(elsewhere.path(), data);
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  const Now now(r);
  for (const bool known : {false, true}) {  // git knows the link
    CAPTURE(known);
    if (known) r.git({"add", "-A"});
    Agree rig(r);
    const auto c = smallest_failing_change(rig, now.a, r.change(), "sum");
    REQUIRE_FALSE(c);
    CHECK(contains(c.error().message, "test_data/a.txt lies outside of the copy"));
    CHECK(test::read(elsewhere / "a.txt") == "new\n");
    CHECK_FALSE(fs::exists(elsewhere / "b.txt"));
  }
}

TEST_CASE("shrink: a link to a folder is no piece of a change") {
  Repo r;
  fs::create_directory_symlink("blocks", r.project.path() / "code");
  r.git({"add", "-A"});
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  CHECK(shown(r.change()) == std::vector<std::string>{"blocks/ring/impl/ring.cpp:3 -1 +1"});
}
#endif

TEST_CASE("shrink: a test that changes its mind stops it") {
  Repo r;
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  const Now now(r);
  Agree rig(r);
  rig.unstable = true;
  const auto c = smallest_failing_change(rig, now.a, r.change(), "sum");
  REQUIRE(c);
  CHECK(contains(c->problem, "unstable"));
  CHECK(c->pieces.empty());
}

TEST_CASE("shrink: the changes of tests are made in every try, what is looked for is code") {
  Repo r;
  r.project.edit("ring/impl/ring.cpp", "return n + 1;", "return n + 2;");
  test::write(r.project.path() / "tests/sum_test.cpp", "// expects 2\n");
  const Now now(r);
  Agree rig(r);
  rig.needs = "tests/sum_test.cpp";
  const auto c = smallest_failing_change(rig, now.a, r.change(), "sum");
  REQUIRE(c);
  REQUIRE(c->pieces.size() == 1);
  CHECK(c->pieces[0].file == "blocks/ring/impl/ring.cpp");
  CHECK(rig.runs >= 4);
  CHECK(rig.without == 0);

  Repo only;
  test::write(only.project.path() / "tests/sum_test.cpp", "// expects 2\n");
  const Now same(only);
  Agree still(only);
  const auto nothing = smallest_failing_change(still, same.a, only.change(), "sum");
  REQUIRE(nothing);
  CHECK(contains(nothing->problem, "only tests"));
  CHECK(still.runs == 0);
}
