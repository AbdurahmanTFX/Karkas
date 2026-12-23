// What a reviewer is told of a change (docs/adr/0095): the guarantees first, what stands behind them, who relied on them.
#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/build/review.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/ksl.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/scripted_rig.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::build;
using base::contains;

namespace {

std::string card(const std::string& id, const std::string& lines) { return "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  any\n" + lines; }

struct State {
  explicit State(const test::CodeProject& p) : schema(std::make_unique<project::Schema>(p.schema())), graph(std::make_unique<analysis::UnitGraph>(analysis::build_units(*schema, test::CodeProject::facts(*schema)))), a(guarantees::assemble(*schema, *graph)) {}
  std::unique_ptr<project::Schema> schema;
  std::unique_ptr<analysis::UnitGraph> graph;
  guarantees::Assembly a;
};

// read calls fse, app says nothing of itself; every formula is written for the code as it is.
struct Lib {
  Lib()
      : p({{"words.ksl", test::words_ksl("type table \"the decoding table\"\ntype frame\ntype order\ncond full \"no room is left\"\n")},
           {"fse/block.ksl", card("fse", "fn      build_table(n) -> int\npart    table fse.cpp\npart    inner inner.cpp\n"
                                         "give    table.G1 builds(table) ev=build_table\ngive    table.G2 keeps(order) ev=sort_table\ngive    inner.G1 verifies(table) ev=check_table\n"
                                         "proof   table.G1 \"the table is built\"\nproof   table.G2 \"the order stays\"\n")},
           {"fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
           {"fse/impl/fse.cpp", "#include \"fse.hpp\"\nint check_table(int n);\nint helper(int n) { return n + 1; }\nint sort_table(int n) { return n * 2; }\n"
                                "int build_table(int n) { return check_table(helper(sort_table(n))); }\n"},
           {"fse/impl/inner.cpp", "int check_table(int n) { return n; }\n"},
           {"read/block.ksl", card("read", "fn      read_frame(n) -> int\ncall    fse:build_table\npart    frame read.cpp\n"
                                           "give    frame.G1 decodes(frame) ev=read_frame rely=\"A1\"\nneed    frame.A1 builds(table)\n")},
           {"read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
           {"read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n); }\n"},
           {"app/block.ksl", card("app", "fn      go(n) -> int\n")},
           {"app/api/app.hpp", "#pragma once\nint go(int n);\n"},
           {"app/impl/app.cpp", "#include \"app.hpp\"\nint go(int n) { return n; }\n"}}) {
    write_hashes();
  }
  void write_hashes() {
    const State s(p);
    for (const auto& b : s.schema->blocks) {
      if (b.parts.empty()) continue;
      auto next = b;
      for (auto& part : next.parts) part.code = guarantees::rest_hash(s.a, *s.a.find(b.id, part.name));
      for (std::size_t i = 0; i < b.gives.size(); ++i) next.gives[i].at = guarantees::evidence_hash(s.a, *s.a.find(b.id, b.gives[i].part), b.gives[i]);
      test::write(p.path() / s.schema->block_dir(b.id).lexically_relative(s.schema->root) / "block.ksl", project::write_block(next));
    }
  }
  // A test that ran these functions as they are now.
  void ran(const std::string& test, const std::vector<std::pair<std::string, std::string>>& units, bool passed = true) {
    const State s(p);
    TestRan result;
    result.passed = passed;
    for (const auto& [block, unit] : units) {
      const auto u = s.graph->find(block, unit);
      REQUIRE(u);
      const auto& at = s.graph->units[*u].at.front();
      result.lines[at.path].push_back(at.from);
    }
    test::ScriptedRig rig(p.path(), {{test, std::move(result)}});
    auto m = measure_tests(rig, *s.graph, {});
    REQUIRE(m);
    std::erase_if(map.tests, [&](const TestFacts& t) { return t.name == test; });
    map.tests.push_back(std::move(m->tests.at(0)));
  }
  [[nodiscard]] Review against(const State& before) const {
    const State now(p);
    return review_of(before.a, now.a, map, p.path());
  }
  test::CodeProject p;
  TestMap map;
};

std::string signs(const Review& r) {
  std::string out;
  for (const auto& l : r.lines) out += std::string(out.empty() ? "" : " ") + l.sign + l.ref;
  return out;
}

// The card of a block without its line that begins so.
void drop_line(Lib& l, const std::string& block, const std::string& start) {
  auto text = test::read(l.p.path() / "blocks" / block / "block.ksl");
  const auto at = text.find(start);
  REQUIRE(at != std::string::npos);
  l.p.set(block + "/block.ksl", text.erase(at, text.find('\n', at) + 1 - at));
}

Review::Line line(const Review& r, const std::string& ref) {
  const auto it = std::ranges::find(r.lines, ref, &Review::Line::ref);
  REQUIRE(it != r.lines.end());
  return *it;
}

}  // namespace

TEST_CASE("review: the same code guarantees the same") {
  Lib l;
  const State before(l.p);
  const auto r = l.against(before);
  CHECK(r.lines.empty());
  CHECK(r.functions == 0);
  CHECK(contains(to_text(r), "no guarantee changed"));
  CHECK(contains(to_markdown(r), "### Guarantees: nothing changed"));
}

TEST_CASE("review: code that changed under a guarantee nobody confirmed since") {
  Lib l;
  l.ran("the table is built", {{"fse", "build_table"}, {"fse", "helper"}, {"fse", "sort_table"}});
  l.ran("the order stays", {{"fse", "sort_table"}});
  l.ran("nothing of it", {{"app", "go"}});
  const State before(l.p);
  l.p.edit("fse/impl/fse.cpp", "return n * 2;", "return n * 3;");
  auto r = l.against(before);
  CHECK(signs(r) == "!fse:table.G2");
  const auto g2 = line(r, "fse:table.G2");
  CHECK(g2.after == "keeps(order)");
  CHECK(g2.trust == "code");
  REQUIRE(g2.tests.size() == 1);
  CHECK(g2.tests[0].state == '?');
  CHECK(r.functions == 1);
  CHECK(r.parts == 1);
  CHECK(r.tests == 2);
  CHECK(r.old == std::vector<std::string>{"the order stays", "the table is built"});
  CHECK(contains(to_text(r), "2 tests run the changed code; 2 not run on it yet: karkas spec tests"));

  // Run on the new code, one of them fails.
  l.ran("the table is built", {{"fse", "build_table"}, {"fse", "helper"}, {"fse", "sort_table"}});
  l.ran("the order stays", {{"fse", "sort_table"}}, false);
  r = l.against(before);
  CHECK(r.old.empty());
  CHECK(r.failing == std::vector<std::string>{"the order stays"});
  CHECK(line(r, "fse:table.G2").tests[0].state == '-');
  const auto text = to_text(r);
  INFO(text);
  CHECK(contains(text, "! fse:table.G2 keeps(order)"));
  CHECK(contains(text, "fails: \"the order stays\""));
  CHECK(contains(text, "karkas spec holds fse:table G2 --human"));
}

TEST_CASE("review: the tests of a changed constant are those of the functions made with it") {
  Lib l;
  l.p.edit("fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }", "constexpr int kStep = 2;\nint sort_table(int n) { return n * kStep; }");
  l.write_hashes();
  l.ran("the order stays", {{"fse", "sort_table"}});
  l.ran("nothing of it", {{"fse", "helper"}});
  const State before(l.p);
  CHECK(l.against(before).tests == 0);
  l.p.edit("fse/impl/fse.cpp", "kStep = 2", "kStep = 3");
  const auto r = l.against(before);
  CHECK(r.functions == 1);
  CHECK(r.tests == 1);
  CHECK(r.old == std::vector<std::string>{"the order stays"});
}

TEST_CASE("review: a guarantee that is gone or says something else, and who relied on it") {
  Lib l;
  l.ran("the order stays", {{"fse", "sort_table"}});
  const State before(l.p);
  l.p.edit("fse/block.ksl", "table.G2 keeps(order)", "table.G2 keeps(order) @full");
  drop_line(l, "fse", "give    table.G1");
  drop_line(l, "fse", "proof   table.G1");
  const auto r = l.against(before);
  CHECK(signs(r) == "-fse:table.G1 ~fse:table.G2");  // what is gone comes first
  const auto gone = line(r, "fse:table.G1");
  CHECK(gone.before == "builds(table)");
  CHECK(gone.after.empty());
  CHECK(gone.relied == std::vector<std::string>{"read:frame.A1"});
  const auto other = line(r, "fse:table.G2");
  CHECK(other.before == "keeps(order)");
  CHECK(other.after == "keeps(order) @full");
  REQUIRE(other.tests.size() == 1);
  CHECK(other.tests[0].state == '+');
  REQUIRE(r.open.size() == 1);
  CHECK(r.open[0].ref == "read:frame.A1");
  CHECK(r.shaken == std::vector<std::string>{"read:frame.G1"});
  CHECK(contains(base::join(r.scopes, " "), "fse"));
  CHECK(r.functions == 0);  // no code changed

  const auto said = to_text(r);
  INFO(said);
  CHECK(contains(said, "- fse:table.G1 builds(table)"));
  CHECK(contains(said, "read:frame.A1 needs builds(table), nobody gives it"));
  CHECK(contains(said, "~ fse:table.G2 keeps(order)  ->  keeps(order) @full"));
  const auto md = to_markdown(r);
  INFO(md);
  CHECK(md.starts_with("### Guarantees: 1 gone, 1 changed\n"));
  CHECK(contains(md, "`fse:table.G2`"));
  CHECK(contains(md, "@full: no room is left"));
  CHECK_FALSE(contains(md, "the decoding table\n\n\n"));
}

TEST_CASE("review: what is gone comes first, then what says something else, what nobody confirmed, what is new") {
  Lib l;
  const State before(l.p);
  l.p.edit("read/impl/read.cpp", "build_table(n)", "build_table(n + 1)");  // the last block of the project
  l.p.edit("fse/block.ksl", "inner.G1 verifies(table)", "inner.G1 verifies(table) @full");
  drop_line(l, "fse", "give    table.G2");
  drop_line(l, "fse", "proof   table.G2");
  l.p.edit("app/block.ksl", "thread  any\n", "thread  any\npart    app\ngive    app.G1 reports(table) ev=go\n");
  CHECK(signs(l.against(before)) == "-fse:table.G2 ~fse:inner.G1 !read:frame.G1 +app:app.G1");
}

TEST_CASE("review: a new guarantee without a test, new code that says nothing, code beside the evidence") {
  Lib l;
  l.ran("nothing of it", {{"app", "go"}});
  const State before(l.p);
  l.p.edit("app/impl/app.cpp", "return n;", "return n + 1;");                                          // no formula there
  l.p.edit("fse/impl/fse.cpp", "return n + 1;", "return n + 2;");                                      // helper is evidence of nothing
  l.p.edit("fse/block.ksl", "give    inner.G1", "give    table.G3 reports(table) ev=helper\ngive    inner.G1");
  const auto r = l.against(before);
  INFO(to_text(r));
  CHECK(signs(r) == "+fse:table.G3");
  CHECK(line(r, "fse:table.G3").tests.empty());
  CHECK(r.silent == std::vector<std::string>{"app:app"});
  CHECK(r.functions == 2);
  CHECK(r.tests == 1);
  CHECK(contains(to_text(r), "no test"));
  CHECK(contains(to_text(r), "changed code without a guarantee: app:app"));
  CHECK(contains(to_markdown(r), "### Guarantees: 1 new\n"));

  Lib m;
  const State old(m.p);
  m.p.edit("fse/impl/fse.cpp", "return n + 1;", "return n + 2;");
  const auto beside = m.against(old);
  CHECK(beside.lines.empty());
  CHECK(beside.beside == std::vector<std::string>{"fse:table"});
  CHECK(contains(to_text(beside), "fse:table"));
  CHECK_FALSE(contains(to_text(beside), "no guarantee changed\n"));
}

TEST_CASE("review: who stands behind a guarantee is told apart from what it says") {
  Lib l;
  l.p.edit("fse/block.ksl", "keeps(order) ev", "keeps(order) src=test ev");
  const State before(l.p);
  l.p.edit("fse/block.ksl", "builds(table) ev", "builds(table) src=human ev");
  l.p.edit("fse/block.ksl", "keeps(order) src=test ev", "keeps(order) ev");
  const auto r = l.against(before);
  CHECK(r.lines.empty());
  REQUIRE(r.trust.size() == 2);
  CHECK(r.trust[0].ref == "fse:table.G1");
  CHECK(r.trust[0].after == "human");
  const auto text = to_text(r);
  INFO(text);
  CHECK(contains(text, "fse:table.G1 builds(table): code -> human"));
  CHECK(contains(text, "fse:table.G2 keeps(order): test -> code"));
  CHECK_FALSE(contains(text, "karkas spec holds"));  // nothing to confirm
}

TEST_CASE("review: a project without formulas says how to get them") {
  test::CodeProject p({{"app/block.ksl", card("app", "fn      go(n) -> int\n")}, {"app/api/app.hpp", "#pragma once\nint go(int n);\n"}, {"app/impl/app.cpp", "#include \"app.hpp\"\nint go(int n) { return n; }\n"}});
  const State before(p);
  p.edit("app/impl/app.cpp", "return n;", "return n + 1;");
  const State now(p);
  const auto r = review_of(before.a, now.a, {}, p.path());
  CHECK_FALSE(r.formulas);
  CHECK(contains(to_text(r), "karkas spec mark"));
  CHECK(to_markdown(r).empty());
}

TEST_CASE("review: of many failing tests five are named, the others counted") {
  Lib l;
  const State before(l.p);
  l.p.edit("fse/impl/fse.cpp", "n * 2", "n * 3");
  for (const char c : std::string("abcdef")) l.ran(std::string("order ") + c, {{"fse", "sort_table"}}, false);
  CHECK(contains(to_text(l.against(before)), "6 tests run the changed code; 6 fail: \"order a\", \"order b\", \"order c\", \"order d\", \"order e\" and 1 more"));
}

TEST_CASE("review: a long list is cut, the count is told") {
  Lib l;
  const State before(l.p);
  std::string more;
  for (int i = 0; i < 60; ++i) more += "give    inner.G" + std::to_string(i + 10) + " verifies(table) ev=check_table\n";
  l.p.edit("fse/block.ksl", "give    inner.G1", more + "give    inner.G1");
  const auto r = l.against(before);
  CHECK(r.lines.size() == 60);
  const auto md = to_markdown(r);
  CHECK(md.starts_with("### Guarantees: 60 new\n"));
  CHECK(contains(md, "20 more"));
  CHECK_FALSE(contains(md, "inner.G69`"));
}
