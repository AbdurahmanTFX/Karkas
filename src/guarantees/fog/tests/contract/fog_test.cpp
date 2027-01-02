// Parts without a formula, by the words of their code and how near they are to what was found (docs/adr/0095).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/fog.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/git_repo.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;
using base::contains;

namespace {

std::string card(const std::string& id, const std::string& lines, const std::string& kind = "leaf") {
  return "@block " + id + "\npurpose does " + id + "\nkind    " + kind + "\nthread  any\n" + lines;
}

// app calls read, read calls fse, fse calls bits; paint and log stand alone. read has a formula.
test::CodeProject::Files files() {
  return {{"words.ksl", test::words_ksl("type table\ntype frame\n")},
          {"app/block.ksl", card("app", "call    read:read_frame\n", "entry")},
          {"app/impl/main.cpp", "#include \"read.hpp\"\nint main() { return read_frame(1); }\n"},
          {"read/block.ksl", card("read", "fn      read_frame(n) -> int\ncall    fse:spread\npart    frame\ngive    frame.G1 decodes(frame)\n")},
          {"read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
          {"read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\n// The offsets of a frame overflow nowhere.\nint read_frame(int n) { return spread(n); }\n"},
          {"fse/block.ksl", card("fse", "fn      spread(n) -> int\ncall    bits:take\n")},
          {"fse/api/fse.hpp", "#pragma once\nint spread(int n);\n"},
          {"fse/impl/fse.cpp", "#include \"fse.hpp\"\n#include \"bits.hpp\"\n// The symbols of the table are spread over its cells.\nstatic int spreadSymbols(int n) { return take(n); }\nint spread(int n) { return spreadSymbols(n); }\n"},
          {"bits/block.ksl", card("bits", "fn      take(n) -> int\n")},
          {"bits/api/bits.hpp", "#pragma once\nint take(int n);\n"},
          {"bits/impl/bits.cpp", "#include \"bits.hpp\"\nint take(int n) { return n & 1; }\n"},
          {"paint/block.ksl", card("paint", "fn      paint_table(n) -> int\n")},
          {"paint/api/paint.hpp", "#pragma once\nint paint_table(int n);\n"},
          {"paint/impl/paint.cpp", "#include \"paint.hpp\"\n// Colours each cell of a table, symbol by symbol.\nint paint_table(int n) { return n; }\n"},
          {"log/block.ksl", card("log", "fn      write_line(n) -> int\n")},
          {"log/api/log.hpp", "#pragma once\nint write_line(int n);\n"},
          {"log/impl/log.cpp", "#include \"log.hpp\"\nint write_line(int n) { const char* text = \"the offsets overflow\"; return text[n]; }\n"}};
}

struct Made {
  explicit Made(const test::CodeProject::Files& of = files()) : project(of), schema(project.schema()), graph(analysis::build_units(schema, test::CodeProject::facts(schema))), a(assemble(schema, graph)) {}
  [[nodiscard]] std::vector<std::string> ids(const std::vector<Guess>& of) const {
    std::vector<std::string> out;
    for (const auto& g : of) out.push_back(a.parts[g.part].id());
    return out;
  }
  [[nodiscard]] std::string dead(int days = 365) const {
    std::vector<std::string> out;
    for (const auto i : cold(a, days)) out.push_back(a.parts[i].id());
    return base::join(out, " ");
  }
  void commit(const std::string& date = {}) const {
    test::git(project.path(), {"init", "-q"});
    (void)test::commit(project.path(), "all of it", date);
  }
  test::CodeProject project;
  project::Schema schema;
  analysis::UnitGraph graph;
  Assembly a;
};

}  // namespace

TEST_CASE("fog: names, comments and texts of the code are compared with the request, word by word") {
  const Made m;
  const auto g = guess(m.a, "Spreading a symbol goes wrong", {}, 5);
  REQUIRE(g.size() == 2);
  CHECK(base::join(m.ids(g), " ") == "fse:fse paint:paint");  // both words, then one
  CHECK(base::join(g[0].words, " ") == "spreading symbol");
  CHECK(g[0].score > g[1].score);
  const auto text = guess(m.a, "OFFSETS OVERFLOW", {}, 5);
  REQUIRE(text.size() == 1);
  CHECK(m.ids(text)[0] == "log:log");  // read speaks of them too, it has a formula already
}

TEST_CASE("fog: what is near the parts that were found counts more, and alone when no word is there") {
  const Made m;
  const auto read = *m.a.find("read:frame");
  const auto alone = guess(m.a, "a cell", {}, 5);  // fse and paint say it once each
  REQUIRE(alone.size() == 2);
  CHECK(alone[0].steps == -1);
  const auto g = guess(m.a, "a cell", {read}, 5);
  CHECK(m.ids(g)[0] == "fse:fse");
  CHECK(g[0].steps == 1);
  CHECK(g[0].score > alone[0].score);
  const auto far = guess(m.a, "\xd0\xbf\xd0\xbb\xd0\xbe\xd1\x85\xd0\xbe", {read}, 5);  // no word of the code
  CHECK(base::join(m.ids(far), " ") == "app:app fse:fse bits:bits");              // one step, one step, two
  CHECK(far[2].steps == 2);
  CHECK(guess(m.a, "\xd0\xbf\xd0\xbb\xd0\xbe\xd1\x85\xd0\xbe").empty());
}

TEST_CASE("fog: no more than asked for, the same every time") {
  const Made m;
  const auto g = guess(m.a, "table symbol overflow", {*m.a.find("read:frame")}, 2);
  CHECK(g.size() == 2);
  CHECK(m.ids(g) == m.ids(guess(m.a, "table symbol overflow", {*m.a.find("read:frame")}, 2)));
  CHECK(guess(m.a, "", {}, 5).empty());
}

TEST_CASE("fog: what nobody uses, no test names and nobody changed for a year is cold") {
  Made m;  // app is started from outside, nobody calls paint and log
  CHECK(m.dead().empty());  // no history: nothing is known
  m.commit("2020-01-31T12:00:00");
  CHECK(m.dead() == "log:log paint:paint");
  CHECK(m.dead(20000).empty());
  test::make_talkative(m.project.path());
  m.project.set("read/tests/contract/read_test.cpp", "// write_lines is another name\nint t() { return paint_table(1); }\n");
  CHECK(m.dead() == "log:log");
  m.project.edit("log/impl/log.cpp", "the offsets", "all offsets");
  CHECK(m.dead().empty());  // somebody is at it
  m.commit();
  CHECK(m.dead().empty());  // today is no year ago
}

TEST_CASE("fog: what a library shows is used by those who have it") {
  auto of = files();
  std::erase_if(of, [](const auto& f) { return f.first.starts_with("app/") || f.first == "paint/block.ksl"; });
  of.emplace_back("paint/block.ksl", card("paint", "fn      paint_table(n) -> int\npart    paint paint.cpp paint.hpp\npart    old old.cpp\n"));
  of.emplace_back("paint/impl/old.cpp", "int old_colours(int n) { return n + 1; }\n");
  const Made m(of);
  m.commit("2020-01-31T12:00:00");
  CHECK(m.dead() == "paint:old");
}
