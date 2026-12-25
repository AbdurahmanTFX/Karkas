#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/claim.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;
using base::contains;

namespace {

std::string card(const std::string& id, const std::string& lines, const std::string& kind = "leaf") {
  return "@block " + id + "\npurpose does " + id + "\nkind    " + kind + "\nthread  any\n" + lines;
}

test::CodeProject::Files files() {
  return {{"words.ksl", test::words_ksl("type table\ntype frame\ntype order\n")},
          {"app/block.ksl", card("app", "call    read:read_frame\n", "entry")},
          {"app/impl/main.cpp", "#include \"read.hpp\"\nint main() { return read_frame(1); }\n"},
          {"read/block.ksl", card("read", "fn      read_frame(n) -> int\ncall    fse:build_table\npart    frame\ngive    frame.G1 decodes(frame)\nneed    frame.A1 builds(table)\n")},
          {"read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
          {"read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\n// Reads one frame of the input.\nint read_frame(int n) {\n  int secret_of_read = build_table(n);\n  return secret_of_read;\n}\n"},
          {"fse/block.ksl", card("fse", "fn      build_table(n) -> int\ncall    deep:dig\npart    table fse.cpp\npart    inner inner.cpp\n"
                                        "give    table.G1 builds(table)\ngive    table.G2 keeps(order) kind=impl\nneed    table.A1 verifies(table)\ngive    inner.G1 verifies(table)\ngive    inner.G2 keeps(order)\n")},
          {"fse/api/fse.hpp", "#pragma once\n// Copyright 2026 Somebody, all rights reserved.\n\n// Builds the table a frame is read with.\nint build_table(int n);\n"},
          {"fse/impl/fse.cpp", "#include \"fse.hpp\"\n#include \"deep.hpp\"\nint check_table(int n, int limit);\n\n// One more.\nstatic int helper(int n) {\n  return n + 1;\n}\n\n"
                               "/* The table:\n * a prefix sum. */\nint build_table(int n) {\n  return check_table(helper(n), 9) + dig(n);\n}\n"},
          {"fse/impl/inner.cpp", "// Says whether the table is whole and sorted.\nint check_table(int n,\n                int limit) {\n  int hidden_body = n;\n  return hidden_body < limit;\n}\n"},
          {"deep/block.ksl", card("deep", "fn      dig(n) -> int\ncall    far:away\n")},
          {"deep/api/deep.hpp", "#pragma once\n// ok\nint dig(int n);\n"},
          {"deep/impl/deep.cpp", "#include \"deep.hpp\"\n#include \"far.hpp\"\n// Goes down as far as it can.\nint dig(int n) { int body_of_dig = away(n); return body_of_dig; }\n"},
          {"far/block.ksl", card("far", "fn      away(n) -> int\n")},
          {"far/api/far.hpp", "#pragma once\nint away(int n);\n"},
          {"far/impl/far.cpp", "#include \"far.hpp\"\nint away(int n) { return n; }\n"}};
}

struct Made {
  Made() : project(files()), schema(project.schema()), graph(analysis::build_units(schema, test::CodeProject::facts(schema))), a(assemble(schema, graph)) {}
  [[nodiscard]] Slice of(const std::string& id, const SliceOptions& o = {}) const { return slice_of(a, *a.find(id), o); }
  test::CodeProject project;
  project::Schema schema;
  analysis::UnitGraph graph;
  Assembly a;
};

}  // namespace

TEST_CASE("slice: the code of the part whole, with the comments above it") {
  const Made m;
  const auto s = m.of("fse:table");
  INFO(s.text);
  CHECK(contains(s.text, "## part fse:table"));
  CHECK(contains(s.text, "// One more.\nstatic int helper(int n) {\n  return n + 1;\n}"));
  CHECK(contains(s.text, "/* The table:\n * a prefix sum. */\nint build_table(int n) {"));
  CHECK(contains(s.text, "blocks/fse/impl/fse.cpp:5-14"));  // two functions that touch are one piece
  CHECK(contains(s.text, "G1 builds(table)"));
  CHECK(contains(s.text, "G2 keeps(order) kind=impl"));
  CHECK(s.truncated.empty());
  CHECK(s.tokens > 50);
}

TEST_CASE("slice: of the neighbours only what they say and the signatures at the border") {
  const Made m;
  const auto s = m.of("fse:table");
  INFO(s.text);
  for (const char* body : {"hidden_body", "secret_of_read", "body_of_dig"}) CHECK_FALSE(contains(s.text, body));
  // Who supplies: the guarantee that is relied on, not everything it says.
  CHECK(contains(s.text, "- fse:inner"));
  CHECK(contains(s.text, "G1 verifies(table)"));
  CHECK(contains(s.text, "int check_table(int n, int limit)"));
  CHECK(base::split(base::replace_all(s.text, "keeps(order)", "\x01"), '\x01').size() == 2);  // its own G2, not the one of fse:inner
  // Who relies on this part, and on what.
  CHECK(contains(s.text, "- read:frame"));
  CHECK(contains(s.text, "relies on G1: A1 builds(table)"));
  // A neighbour without a formula: its signature and what its comment says.
  CHECK(contains(s.text, "- deep:deep [fog"));
  CHECK(contains(s.text, "int dig(int n)  // Goes down as far as it can."));
  // Farther away: names only.
  CHECK(contains(s.text, "far (does far)"));
  CHECK_FALSE(contains(s.text, "int away(int n)"));
  CHECK(contains(s.text, "app (does app)"));
}

TEST_CASE("slice: over the budget the least tied neighbours are left out and named, the code stays") {
  const Made m;
  const auto full = m.of("fse:table");
  SliceOptions o;
  o.budget = full.tokens * 2 / 3;
  const auto s = m.of("fse:table", o);
  INFO(s.text);
  CHECK(contains(s.text, "int build_table(int n) {"));
  CHECK_FALSE(s.truncated.empty());
  CHECK(contains(s.text, "left out"));
  for (const auto& id : s.truncated) CHECK(contains(s.text, id));
  CHECK(s.tokens < full.tokens);
  o.budget = 1;
  CHECK(contains(m.of("fse:table", o).text, "int build_table(int n) {"));
}

TEST_CASE("slice: only some functions when only they changed") {
  const Made m;
  SliceOptions o;
  o.only = {*m.graph.find("fse", "helper")};
  const auto s = m.of("fse:table", o);
  INFO(s.text);
  CHECK(contains(s.text, "return n + 1;"));
  CHECK_FALSE(contains(s.text, "return check_table("));
  CHECK(contains(s.text, "int build_table(int n)"));  // still named by its signature
}

TEST_CASE("slice: signatures and comments") {
  const Made m;
  auto unit = [&](const char* block, const char* name) { return *m.graph.find(block, name); };
  CHECK(signature_of(m.a, unit("fse", "check_table")) == "int check_table(int n, int limit)");
  CHECK(signature_of(m.a, unit("fse", "build_table")) == "int build_table(int n)");
  test::CodeProject p({{"io/block.ksl", card("io", "")}, {"io/api/io.hpp", "#pragma once\nstruct Ring {\n  [[nodiscard]] int pop(int n) const;\n  Ring(int n) : size(n) {}\n  int size;\n};\n"}, {"io/impl/io.cpp", "#include \"io.hpp\"\nint Ring::pop(int n) const { return n; }\n"}});
  const auto schema = p.schema();
  const auto g = analysis::build_units(schema, test::CodeProject::facts(schema));
  const auto a = assemble(schema, g);
  CHECK(signature_of(a, *g.find("io", "Ring::pop")) == "int Ring::pop(int n) const");
  CHECK(signature_of(a, *g.find("io", "Ring::Ring")) == "Ring::Ring(int n)");
  CHECK(signature_of(a, *g.find("io", "Ring")) == "struct Ring");
  CHECK(comment_of(m.a, unit("fse", "build_table")) == "Builds the table a frame is read with.");
  CHECK(comment_of(m.a, unit("fse", "helper")) == "");       // two words say nothing
  CHECK(comment_of(m.a, unit("deep", "dig")) == "Goes down as far as it can.");  // the declaration has none, the body does
  CHECK(comment_of(m.a, unit("far", "away")) == "");
}

TEST_CASE("slice: other languages, a class with its methods, a hidden link") {
  test::CodeProject p({{"a/block.ksl", card("a", "")},
                       {"a/work.py", "import os\n\nclass Ring:\n    \"\"\"Keeps the last values that came in.\"\"\"\n\n    def push(self, x):\n        self.x = x\n\n\ndef home():\n    return os.environ['KK_HOME']\n"},
                       {"b/block.ksl", card("b", "")},
                       {"b/other.py", "import os\n\n# Finds the folder of the user.\ndef find():\n    return os.environ['KK_HOME']\n"}},
                      "@project toy\nlang python\n");
  const auto schema = p.schema();
  const auto g = analysis::build_units(schema, test::CodeProject::facts(schema));
  const auto a = assemble(schema, g);
  const auto s = slice_of(a, *a.find("a:a"));
  INFO(s.text);
  CHECK(contains(s.text, "class Ring:"));
  CHECK(contains(s.text, "self.x = x"));
  CHECK(contains(s.text, "- b:b"));
  CHECK(contains(s.text, "env:KK_HOME"));
  CHECK(signature_of(a, *g.find("a", "home")) == "def home()");
  CHECK(signature_of(a, *g.find("a", "Ring.push")) == "def Ring.push(self, x)");
}

TEST_CASE("slice: what everybody touches is no link") {
  test::CodeProject::Files f;
  for (int i = 0; i < 9; ++i) {
    const auto id = "b" + std::to_string(i);
    f.push_back({id + "/block.ksl", card(id, "")});
    f.push_back({id + "/" + id + ".py", "import os\n\ndef find_" + id + "():\n    return os.environ['KK_HOME'] + open('conf/" + std::string(i < 2 ? "own" : id) + ".toml').read()\n"});
  }
  test::CodeProject p(f, "@project toy\nlang python\n");
  const auto schema = p.schema();
  const auto g = analysis::build_units(schema, test::CodeProject::facts(schema));
  const auto a = assemble(schema, g);
  const auto s = slice_of(a, *a.find("b0:b0"));
  INFO(s.text);
  CHECK(contains(s.text, "- b1:b1 [fog; file:conf/own.toml]"));
  CHECK_FALSE(contains(s.text, "- b5:b5"));
  CHECK(contains(s.text, "env:KK_HOME (8 other parts)"));
}

TEST_CASE("slice: the words near a part with what they mean, of the others the names") {
  auto f = files();
  f[0].second = test::words_ksl("type table\ntype fse_table is=table\ntype frame\ntype order\ntype window_colour is=colour\ntype colour\ntype helper_function\ncond multithread\narea format\n");
  const test::CodeProject project(f);
  const auto schema = project.schema();
  const auto graph = analysis::build_units(schema, test::CodeProject::facts(schema));
  const auto a = assemble(schema, graph);
  const auto near = words_near(a, *a.find("fse:table"));
  INFO(near);
  auto told = [&](const std::string& start) { return contains("\n" + near, "\n" + start) && contains(near, start + " \""); };
  CHECK(told("type    table"));       // its formula says it
  CHECK(told("type    order"));
  CHECK(told("type    fse_table is=table"));  // the file and the function are called so
  CHECK(told("type    frame"));  // who uses it says it
  CHECK_FALSE(told("type    window_colour is=colour"));
  CHECK(contains(near, "other types: colour, helper_function, window_colour"));
  CHECK(told("cond    multithread"));  // conditions and areas are few and all told
  CHECK(told("area    format"));

  const auto predicates = predicates_text(schema.words);
  CHECK(contains(predicates, "decodes(in) \""));
  CHECK(contains(predicates, "displays(in, inv) \""));
}

TEST_CASE("slice: the words of a few claims with what they mean, each once") {
  auto f = files();
  f[0].second = test::words_ksl("type table \"the decoding table\"\ntype frame \"what is read\"\ntype order\ncond multithread \"several threads at once\"\n");
  const test::CodeProject project(f);
  const auto schema = project.schema();
  const auto one = *project::parse_claim("builds(table) @multithread"), two = *project::parse_claim("reads(table)"), unknown = *project::parse_claim("reads(nothing_known)");
  const auto said = words_of(schema.words, {&one, &two, &unknown});
  INFO(said);
  CHECK(said.starts_with("table: the decoding table\n@multithread: several threads at once\n"));
  CHECK(said.find("table:") == said.rfind("table:"));
  CHECK_FALSE(contains(said, "frame"));
  CHECK_FALSE(contains(said, "builds"));
  CHECK(contains(words_of(schema.words, {&one}, true), "builds(out): "));
}
