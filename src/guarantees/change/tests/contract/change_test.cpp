#include <doctest/doctest.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/ksl.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;

namespace {

constexpr const char* kFse = "blocks/lib/fse/block.ksl";
constexpr const char* kRead = "blocks/lib/read/block.ksl";

std::string card(const std::string& id, const std::string& lines, const std::string& kind = "leaf") {
  return "@block " + id + "\npurpose does " + id + "\nkind    " + kind + "\n" + (kind == "group" ? "" : "thread  any\n") + lines;
}

struct State {
  explicit State(const test::CodeProject& p) : schema(std::make_unique<project::Schema>(p.schema())), graph(std::make_unique<analysis::UnitGraph>(analysis::build_units(*schema, test::CodeProject::facts(*schema)))), a(assemble(*schema, *graph)) {}
  std::unique_ptr<project::Schema> schema;
  std::unique_ptr<analysis::UnitGraph> graph;
  Assembly a;
};

// lib.read calls lib.fse; every formula written for the code as it is.
struct Lib {
  Lib() : p({{"words.ksl", test::words_ksl("type table\ntype frame\ntype order\ncond multithread\n")},
             {"lib/block.ksl", card("lib", "", "group")},
             {"lib/fse/block.ksl", card("lib.fse", "fn      build_table(n) -> int\n"
                                                   "part    table fse.cpp\npart    inner inner.cpp\n"
                                                   "give    table.G1 builds(table) ev=build_table\ngive    table.G2 keeps(order) ev=sort_table,build_table\n"
                                                   "give    inner.G1 verifies(table) ev=check_table\n")},
             {"lib/fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
             {"lib/fse/impl/fse.cpp", "#include \"fse.hpp\"\nint check_table(int n);\nint helper(int n) { return n + 1; }\nint sort_table(int n) { return n * 2; }\n"
                                      "int build_table(int n) { return check_table(helper(sort_table(n))); }\n"},
             {"lib/fse/impl/inner.cpp", "int check_table(int n) { return n; }\n"},
             {"lib/read/block.ksl", card("lib.read", "fn      read_frame(n) -> int\ncall    lib.fse:build_table\n"
                                                     "part    frame read.cpp\ngive    frame.G1 decodes(frame) ev=read_frame\nneed    frame.A1 builds(table)\n")},
             {"lib/read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
             {"lib/read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n); }\n"}}) {
    write_hashes();
  }
  // What edit.marks does when a formula is written.
  void write_hashes() {
    const State s(p);
    for (const auto& b : s.schema->blocks) {
      if (b.parts.empty()) continue;
      auto next = b;
      for (auto& part : next.parts) part.code = rest_hash(s.a, *s.a.find(b.id, part.name));
      for (std::size_t i = 0; i < b.gives.size(); ++i) next.gives[i].at = evidence_hash(s.a, *s.a.find(b.id, b.gives[i].part), b.gives[i]);
      test::write(p.path() / s.schema->block_dir(b.id).lexically_relative(s.schema->root) / "block.ksl", project::write_block(next));
    }
  }
  void edit(const std::string& path, const std::string& from, const std::string& to) { p.edit(path, from, to); }
  // "lib.fse:table G1,G2 rest"
  [[nodiscard]] std::string behind_now() const {
    const State s(p);
    std::vector<std::string> out;
    for (const auto& b : behind(s.a)) {
      std::vector<std::string> ids;
      for (const auto* g : b.claims) ids.push_back("G" + std::to_string(g->id));
      out.push_back(s.a.parts[b.part].id() + " " + base::join(ids, ",") + (b.rest ? " rest" : ""));
    }
    return base::join(out, "; ");
  }
  [[nodiscard]] std::string codes() const {
    const State s(p);
    std::vector<std::string> out;
    for (const auto& i : check_formulas(s.a)) out.push_back(i.code + " " + i.block + ": " + i.message);
    return base::join(out, "\n");
  }
  test::CodeProject p;
};

}  // namespace

TEST_CASE("change: a formula written for the code is not behind it, comments and places do not count") {
  Lib l;
  CHECK(l.behind_now() == "");
  CHECK(l.codes() == "");
  l.edit("lib/fse/impl/fse.cpp", "int helper(int n) { return n + 1; }\n", "// what it does\nint helper(int n) {\n  return n + 1;  // one more\n}\n");
  CHECK(l.behind_now() == "");
  // sort_table moves to a file of its own, of the same part.
  l.edit("lib/fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }\n", "int sort_table(int n);\n");
  l.p.set("lib/fse/impl/sort.cpp", "int sort_table(int n) { return n * 2; }\n");
  l.edit("lib/fse/block.ksl", " fse.cpp\n", " fse.cpp sort.cpp\n");
  CHECK(l.behind_now() == "");
}

TEST_CASE("change: only the guarantees whose evidence changed are behind") {
  Lib l;
  l.edit("lib/fse/impl/fse.cpp", "return n * 2;", "return n * 3;");
  CHECK(l.behind_now() == "lib.fse:table G2");
  const auto codes = l.codes();
  CHECK(base::contains(codes, "G30 lib.fse: "));
  CHECK(base::contains(codes, "table.G2"));
  CHECK_FALSE(base::contains(codes, "table.G1"));
  l.edit("lib/fse/impl/fse.cpp", "int build_table(int n) {", "int build_table(int n, int m = 0) {");
  CHECK(l.behind_now() == "lib.fse:table G1,G2");
}

TEST_CASE("change: code that is evidence of nothing makes the whole part behind") {
  Lib l;
  l.edit("lib/fse/impl/fse.cpp", "return n + 1;", "return n + 2;");
  CHECK(l.behind_now() == "lib.fse:table  rest");
  l.write_hashes();
  CHECK(l.behind_now() == "");
  l.edit("lib/fse/impl/fse.cpp", "int sort_table", "int brand_new(int n) { return n; }\nint sort_table");
  CHECK(l.behind_now() == "lib.fse:table  rest");
  CHECK(base::contains(l.codes(), "G30 lib.fse: "));
}

TEST_CASE("change: a part without a formula has nothing to be behind") {
  Lib l;
  l.edit("lib/fse/block.ksl", "part    inner ", "part    more\npart    inner ");
  CHECK(l.codes() == "");
}

TEST_CASE("change: evidence that left the part or the code") {
  Lib l;
  l.edit("lib/fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }\n", "");
  CHECK(l.behind_now() == "lib.fse:table G2");
  CHECK(base::contains(l.codes(), "G31 lib.fse: "));
  CHECK(base::contains(l.codes(), "sort_table"));
  // The function is in another part now: it still is what it was, but the guarantee belongs there.
  Lib m;
  m.edit("lib/fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }\n", "int sort_table(int n);\n");
  m.edit("lib/fse/impl/inner.cpp", "int check_table", "int sort_table(int n) { return n * 2; }\nint check_table");
  CHECK(m.behind_now() == "lib.fse:table G2; lib.fse:inner  rest");
  CHECK(base::contains(m.codes(), "G31 lib.fse: "));
  CHECK_FALSE(base::contains(m.codes(), "the code changed under"));  // G31 says it better
  CHECK(base::contains(m.codes(), "lib.fse:inner"));
  // A requirement stands in a document, not in the code.
  Lib r;
  r.edit("lib/read/block.ksl", "decodes(frame) ev=read_frame", "decodes(frame) src=requirement ev=docs/format.md");
  CHECK_FALSE(base::contains(r.codes(), "G31"));
}

TEST_CASE("change: a function with a new name and the same code is recognised") {
  Lib l;
  l.edit("lib/fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }", "int order_table(int n) { return n * 2; }");
  l.edit("lib/fse/impl/fse.cpp", "helper(sort_table(n))", "helper(order_table(n))");
  const State s(l.p);
  CHECK(renames(s.a).empty());  // build_table calls it, so the evidence of G2 changed by more than a name
  Lib m;
  m.edit("lib/fse/block.ksl", "ev=sort_table,build_table", "ev=sort_table");
  m.write_hashes();
  m.edit("lib/fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }", "int order_table(int n) { return n * 2; }");
  const State t(m.p);
  const auto r = renames(t.a);
  REQUIRE(r.size() == 1);
  CHECK(r[0].block == "lib.fse");
  CHECK(r[0].from == "sort_table");
  CHECK(r[0].to == "order_table");
  // Two functions with that code: nobody can say which.
  m.edit("lib/fse/impl/fse.cpp", "int helper", "int other_table(int n) { return n * 2; }\nint helper");
  CHECK(renames(State(m.p).a).empty());
}

TEST_CASE("change: circles of calls and of assumptions, a supplier that says less now") {
  Lib l;
  l.edit("lib/fse/impl/inner.cpp", "int check_table(int n) { return n; }", "int sort_table(int n);\nint check_table(int n) { return n > 9 ? n : sort_table(n + 1); }");
  l.edit("lib/fse/impl/fse.cpp", "int sort_table(int n) { return n * 2; }", "int sort_table(int n) { return n > 5 ? n : check_table(n); }");
  auto codes = l.codes();
  CHECK(base::contains(codes, "G32 lib.fse: "));
  CHECK(base::contains(codes, "check_table"));
  Lib m;
  m.edit("lib/fse/block.ksl", "give    inner.G1", "need    table.A1 verifies(table)\nneed    inner.A1 builds(table) by=table.G1\ngive    inner.G1");
  codes = m.codes();
  CHECK(base::contains(codes, "G33 lib.fse: "));
  CHECK(base::contains(codes, "lib.fse:inner.G1"));
  Lib n;
  n.edit("lib/read/block.ksl", "frame.A1 builds(table)", "frame.A1 builds(table) by=lib.fse:inner.G1");
  CHECK(base::contains(n.codes(), "G34 lib.read: "));
}

TEST_CASE("change: what two states guarantee differently, and who relied on it") {
  Lib l;
  const State before(l.p);
  CHECK(delta_of(before.a, before.a).empty());
  l.edit("lib/fse/block.ksl", "table.G1 builds(table)", "table.G1 builds(table) @multithread");
  l.edit("lib/fse/block.ksl", "give    inner.G1 verifies(table)", "give    inner.G2 reads(table)");
  const State after(l.p);
  const auto d = delta_of(before.a, after.a);
  const auto text = to_text(d);
  INFO(text);
  std::vector<std::string> lines;
  for (const auto& x : d.lines) lines.push_back(std::string(1, x.sign) + " " + x.ref + " " + x.before + ">" + x.after);
  CHECK(base::join(lines, "; ") == "- lib.fse:inner.G1 verifies(table)>; + lib.fse:inner.G2 >reads(table); ~ lib.fse:table.G1 builds(table)>builds(table) @multithread");
  REQUIRE(d.open.size() == 1);
  CHECK(d.open[0].ref == "lib.read:frame.A1");
  CHECK(d.open[0].was == "lib.fse:table.G1");
  CHECK(base::join(d.shaken, " ") == "lib.read:frame.G1");
  CHECK(base::join(d.scopes, " ") == "lib lib.fse");  // lib.read says what it said, but nobody gives what it needs
  CHECK(base::contains(text, "lib.read:frame.A1"));
}

TEST_CASE("change: nothing spreads from a part whose formula stayed the same") {
  Lib l;
  const State before(l.p);
  l.edit("lib/fse/impl/fse.cpp", "return n * 2;", "return n * 3;");
  const State after(l.p);
  const auto d = delta_of(before.a, after.a);
  CHECK(d.lines.empty());
  CHECK(d.open.empty());
  CHECK(d.scopes.empty());
  CHECK(base::join(d.behind, " ") == "lib.fse:table");
}

TEST_CASE("change: the analyzer of the program checks the formulas along with the drift") {
  Lib l;
  auto codes = [&] {
    std::string out;
    for (const auto& i : check_code(State(l.p).a.schema[0])) out += i.code + " " + i.block + "\n";
    return out;
  };
  CHECK_FALSE(base::contains(codes(), "G3"));
  l.edit("lib/fse/impl/fse.cpp", "return n * 2;", "return n * 3;");
  l.edit("lib/read/impl/read.cpp", "#include \"fse.hpp\"", "#include \"fse.hpp\"\n#include \"nowhere.hpp\"");
  CHECK(base::contains(codes(), "G30 lib.fse"));
  const auto a = code_analyzer();
  CHECK(a->version() != "");
  const State s(l.p);
  const auto out = a->check(*s.schema, test::CodeProject::facts(*s.schema));
  CHECK(std::ranges::is_sorted(out.issues, [](const auto& x, const auto& y) { return std::tie(x.loc.file, x.loc.line, x.code) < std::tie(y.loc.file, y.loc.line, y.code); }));
  CHECK(std::ranges::any_of(out.issues, [](const auto& i) { return i.code == "G30"; }));
}
