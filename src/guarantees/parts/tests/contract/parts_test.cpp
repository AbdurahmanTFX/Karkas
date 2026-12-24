#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/ksl.hpp"

using namespace kk;
using namespace kk::guarantees;
using analysis::Unit;
using analysis::UnitGraph;

namespace {

// A block "b" written as units: name, file, lines, whom it calls.
struct Row {
  std::string name, file;
  int lines = 10;
  std::vector<std::string> calls;
};
UnitGraph graph(std::vector<Row> rows) {
  UnitGraph g;
  std::ranges::sort(rows, {}, &Row::name);
  std::map<std::string, std::size_t> at;
  for (const auto& r : rows) {
    Unit u;
    u.block = "b";
    u.name = r.name;
    u.kind = r.name == r.file ? "file" : "function";
    u.at.push_back({"blocks/b/impl/" + r.file, 1, r.lines, false});
    u.lines = r.lines;
    u.hash = "h" + r.name + std::to_string(r.lines);
    at[r.name] = g.units.size();
    g.units.push_back(std::move(u));
  }
  for (const auto& r : rows) {
    for (const auto& c : r.calls) g.edges.push_back({at.at(r.name), at.at(c), true});
  }
  std::ranges::sort(g.edges, [](const auto& a, const auto& b) { return std::tie(a.from, a.to) < std::tie(b.from, b.to); });
  return g;
}

project::Block block(const std::string& lines) {
  auto b = project::parse_block_text("@block b\npurpose does b\nkind leaf\nthread any\n" + lines, "blocks/b/block.ksl");
  REQUIRE(b);
  return *b;
}

std::string names(const UnitGraph& g, const BlockParts& p, std::string_view part) {
  std::vector<std::string> out;
  const auto* x = p.find(part);
  REQUIRE_MESSAGE(x != nullptr, std::string(part));
  for (const auto u : x->units) out.push_back(g.units[u].name);
  return base::join(out, " ");
}
using List = std::vector<std::string>;

project::Block with(const Division& d) {
  project::Block b;
  b.id = "b";
  b.parts = d.parts;
  return b;
}
std::string show(const Division& d) {
  std::string out;
  for (const auto& p : d.parts) out += p.name + ": " + base::join(p.units, ", ") + "\n";
  for (const auto& n : d.notes) out += "note " + n + "\n";
  return out;
}

}  // namespace

TEST_CASE("parts: a small block is one part that holds everything") {
  const auto g = graph({{"open", "io.cpp", 100, {"check"}}, {"check", "io.cpp", 20, {}}, {"close", "close.cpp", 30, {}}});
  const auto d = divide(g, "b");
  REQUIRE(d.parts.size() == 1);
  CHECK(d.parts[0].name == "b");
  CHECK(d.parts[0].units.empty());
  const auto p = parts_of(g, with(d));
  CHECK(names(g, p, "b") == "check close open");
  CHECK(p.parts[0].lines == 150);
  // Without any line it is the same part, only not declared.
  const auto none = parts_of(g, block(""));
  REQUIRE(none.parts.size() == 1);
  CHECK(none.parts[0].name == "b");
  CHECK_FALSE(none.parts[0].declared);
  CHECK(none.parts[0].units.size() == 3);
}

TEST_CASE("parts: files of a larger block are parts, a header goes with its source, a small file with the one it is tied to") {
  const auto g = graph({{"parse", "parse.cpp", 200, {"token"}}, {"Node", "parse.hpp", 30, {}}, {"token", "lex.cpp", 180, {}}, {"print", "print.cpp", 150, {"indent"}}, {"indent", "util.cpp", 12, {}}});
  const auto d = divide(g, "b");
  INFO(show(d));
  REQUIRE(d.parts.size() == 3);
  CHECK(d.parts[0].name == "lex");
  CHECK(d.parts[0].units == List{"lex.cpp"});
  CHECK(d.parts[1].name == "parse");
  CHECK(d.parts[1].units == List{"parse.cpp", "parse.hpp"});
  CHECK(d.parts[2].name == "print");
  CHECK(d.parts[2].units == List{"print.cpp", "util.cpp"});
}

TEST_CASE("parts: a large file falls apart where it is tied least, circles stay whole") {
  // Two families of functions in one file; one call between them; a circle inside the second.
  std::vector<Row> rows;
  for (int i = 0; i < 6; ++i) rows.push_back({"read_" + std::to_string(i), "all.cpp", 50, {}});
  for (int i = 0; i < 6; ++i) rows.push_back({"write_" + std::to_string(i), "all.cpp", 50, {}});
  for (int i = 1; i < 6; ++i) rows[0].calls.push_back("read_" + std::to_string(i));
  for (int i = 2; i < 6; ++i) rows[1].calls.push_back("read_" + std::to_string(i));
  for (int i = 1; i < 6; ++i) rows[6].calls.push_back("write_" + std::to_string(i));
  rows[11].calls.push_back("write_0");  // the circle
  rows[7].calls.push_back("write_2");
  rows[0].calls.push_back("write_3");
  const auto g = graph(rows);
  const auto d = divide(g, "b");
  INFO(show(d));
  REQUIRE(d.parts.size() == 2);
  const auto p = parts_of(g, with(d));
  CHECK(p.missing.empty());
  for (const auto& part : p.parts) {
    std::set<std::string> family;
    for (const auto u : part.units) family.insert(g.units[u].name.substr(0, 4));
    CHECK(family.size() == 1);
    CHECK(part.lines == 300);
  }
  CHECK(cut_circles(g, p).empty());
  // The same division again, and after a function more.
  CHECK(show(divide(g, "b")) == show(d));
  rows.push_back({"write_6", "all.cpp", 20, {"write_1"}});
  const auto more = graph(rows);
  const auto after = parts_of(more, with(d));
  CHECK(after.part_of(*more.find("b", "write_6")) == after.part_of(*more.find("b", "write_1")));
}

TEST_CASE("parts: a function longer than a part is one, and it is said") {
  const auto g = graph({{"huge", "a.cpp", 900, {}}, {"small", "a.cpp", 80, {}}});
  const auto d = divide(g, "b");
  REQUIRE(d.parts.size() == 2);
  REQUIRE(d.notes.size() == 1);
  CHECK(base::contains(d.notes[0], "huge"));
  CHECK(base::contains(d.notes[0], "900 lines"));
}

TEST_CASE("parts: a circle longer than a part stays together") {
  std::vector<Row> rows;
  for (int i = 0; i < 10; ++i) rows.push_back({"f" + std::to_string(i), "a.cpp", 60, {"f" + std::to_string((i + 1) % 10)}});
  const auto g = graph(rows);
  const auto d = divide(g, "b");
  CHECK(d.parts.size() == 1);
  CHECK(d.notes.size() == 1);
  const auto p = parts_of(g, block("part one f0 f1 f2\npart two f3\n"));
  REQUIRE(cut_circles(g, p).size() == 1);
  CHECK(cut_circles(g, p)[0].size() == 10);
}

TEST_CASE("parts: where a unit belongs") {
  auto rows = std::vector<Row>{{"Ring", "ring.cpp", 20, {}},      {"Ring::pop", "ring.cpp", 20, {}}, {"Ring::push", "ring.cpp", 20, {}}, {"free", "ring.cpp", 10, {}},
                               {"a.cpp:help", "a.cpp", 10, {}},   {"b.cpp:help", "b.cpp", 10, {}},   {"walk", "walk.cpp", 10, {"free"}}, {"alone", "alone.cpp", 10, {}},
                               {"a.cpp", "a.cpp", 0, {}}};
  const auto g = graph(rows);
  const auto p = parts_of(g, block("part ring Ring\npart pop Ring::pop a.cpp:help\npart file ring.cpp gone.cpp nobody\npart helps help\n"));
  CHECK(names(g, p, "ring") == "Ring Ring::push alone");  // a class with its methods, and what is tied to nothing
  CHECK(names(g, p, "pop") == "Ring::pop a.cpp a.cpp:help");       // named by itself
  CHECK(names(g, p, "file") == "free walk");                 // by the file, and by the one call it makes
  CHECK(names(g, p, "helps") == "b.cpp:help");                  // both files' help, but one has its place
  CHECK(base::join(p.missing, " ") == "gone.cpp nobody");
  CHECK(p.part_of(*g.find("b", "alone")) == 0);
  REQUIRE(p.unlisted.size() == 2);  // the rest of a file cannot be listed: it goes with the functions of its file
  CHECK(g.units[p.unlisted[0]].name == "alone");
  CHECK(g.units[p.unlisted[1]].name == "walk");
  // A part that names nothing takes what is left.
  const auto rest = parts_of(g, block("part ring Ring\npart rest\n"));
  CHECK(names(g, rest, "rest") == "a.cpp a.cpp:help alone b.cpp:help free walk");
  CHECK(rest.unlisted.empty());
}

TEST_CASE("parts: a circle over two files stays together, the files keep the rest") {
  std::vector<Row> rows;
  for (int i = 0; i < 6; ++i) rows.push_back({"a" + std::to_string(i), "a.cpp", 50, i == 0 ? List{} : List{"a0"}});
  for (int i = 0; i < 6; ++i) rows.push_back({"b" + std::to_string(i), "b.cpp", 50, i == 0 ? List{} : List{"b0"}});
  rows.push_back({"ping", "a.cpp", 10, {"pong", "a0"}});
  rows.push_back({"pong", "b.cpp", 10, {"ping"}});
  const auto g = graph(rows);
  const auto d = divide(g, "b");
  INFO(show(d));
  REQUIRE(d.parts.size() == 2);
  const auto p = parts_of(g, with(d));
  CHECK(cut_circles(g, p).empty());
  CHECK(p.missing.empty());
  // Nearly the whole file is one part: the file is listed, not its functions; the one function that left it is named.
  CHECK(base::join(d.parts[0].units, " ") == "a.cpp pong");
  CHECK(base::join(d.parts[1].units, " ") == "b.cpp");
  CHECK(names(g, p, "a") == "a0 a1 a2 a3 a4 a5 ping pong");
}

TEST_CASE("parts: a class in several files is divided by them") {
  // The class and what is written beside it, methods in files of their own.
  std::vector<Row> rows{{"Run", "run.hpp", 60, {}}, {"Run::start", "run.cpp", 150, {}}, {"Run::plan", "plan.cpp", 250, {}}, {"Run::finish", "finish.cpp", 200, {"Run::plan"}}};
  const auto g = graph(rows);
  const auto d = divide(g, "b");
  INFO(show(d));
  REQUIRE(d.parts.size() == 3);
  const auto p = parts_of(g, with(d));
  CHECK(names(g, p, "finish") == "Run::finish");
  CHECK(names(g, p, "plan") == "Run::plan");
  CHECK(names(g, p, "run") == "Run Run::start");
  // The class named by one part, a file by another: the file says more, unless the class is written in it.
  const auto by = parts_of(g, block("part run Run\npart plan plan.cpp\n"));
  CHECK(names(g, by, "plan") == "Run::plan");
  CHECK(names(g, by, "run") == "Run Run::finish Run::start");
}

TEST_CASE("parts: a part is named after what it is for, not after a constant or a number") {
  std::vector<Row> rows{{"Box", "box.cpp", 60, {}}, {"Box::Box", "box.cpp", 60, {"json"}}, {"json", "box.cpp", 1, {}}};
  for (int i = 0; i < 5; ++i) rows.push_back({"Box::m" + std::to_string(i), "box.cpp", 50, {"Box"}});
  for (int i = 0; i < 5; ++i) rows.push_back({"walk" + std::to_string(i), "box.cpp", 50, i == 0 ? List{"Box::Box", "json"} : List{"Box::Box", "json", "walk0"}});
  const auto d = divide(graph(rows), "b");
  INFO(show(d));
  REQUIRE(d.parts.size() == 2);
  for (const auto& x : d.parts) {
    CHECK(x.name != "json");
    CHECK_FALSE(base::contains(x.name, "_2"));
  }
}

TEST_CASE("parts: a prefix every name of a block has is left out of the names of its parts") {
  std::vector<Row> rows;
  for (int i = 0; i < 6; ++i) rows.push_back({"ZSTD_read" + std::to_string(i), "all.c", 60, i == 0 ? List{} : List{"ZSTD_read0"}});
  for (int i = 0; i < 6; ++i) rows.push_back({"ZSTD_fill" + std::to_string(i), "all.c", 60, i == 0 ? List{} : List{"ZSTD_fill0"}});
  rows.push_back({"help", "all.c", 20, {"ZSTD_fill0"}});
  const auto d = divide(graph(rows), "b");
  INFO(show(d));
  REQUIRE(d.parts.size() == 2);
  for (const auto& p : d.parts) CHECK_FALSE(p.name.starts_with("zstd"));
}

TEST_CASE("parts: the hash follows names and code, not files and order") {
  auto rows = std::vector<Row>{{"a", "x.cpp", 10, {}}, {"b", "x.cpp", 20, {}}};
  const auto g = graph(rows);
  const auto one = units_hash(g, {0, 1});
  CHECK(units_hash(g, {1, 0}) == one);
  rows[0].file = "y.cpp";
  CHECK(units_hash(graph(rows), {0, 1}) == one);
  rows[0].lines = 11;
  CHECK(units_hash(graph(rows), {0, 1}) != one);
  auto swapped = g;
  std::swap(swapped.units[0].hash, swapped.units[1].hash);  // two functions changed their names
  CHECK(units_hash(swapped, {0, 1}) != one);
}

TEST_CASE("parts: a division is kept, what is gone leaves it, what grew is divided when asked") {
  auto rows = std::vector<Row>{{"parse", "parse.cpp", 200, {}}, {"token", "lex.cpp", 180, {}}, {"print", "print.cpp", 150, {}}};
  const auto b = block("part front code=0123456789abcdef parse.cpp lex.cpp\npart out print.cpp gone\npart dead gone.cpp\ngive front.G1 parses(text, file)\n");
  auto d = keep(graph(rows), b, false);
  INFO(show(d));
  REQUIRE(d.parts.size() == 2);
  CHECK(d.parts[0].name == "front");
  CHECK(d.parts[0].code == "0123456789abcdef");
  CHECK(d.parts[1].units == List{"print.cpp"});
  CHECK(d.notes.size() == 1);  // dead left with its name
  for (int i = 0; i < 12; ++i) rows.push_back({"p" + std::to_string(i), "print.cpp", 40, i % 2 == 0 ? List{} : List{"p" + std::to_string(i - 1)}});
  d = keep(graph(rows), b, false);
  CHECK(d.parts.size() == 2);
  CHECK(std::ranges::any_of(d.notes, [](const auto& n) { return base::contains(n, "out: 630 lines"); }));
  d = keep(graph(rows), b, true);
  INFO(show(d));
  CHECK(d.parts.size() >= 3);
  CHECK(d.parts[0].name == "front");
  CHECK(std::ranges::any_of(d.parts, [](const auto& p) { return p.name == "out"; }));  // the formula of a part finds its part
  const auto g = graph(rows);
  auto after = b;
  after.parts = d.parts;
  for (const auto& p : parts_of(g, after).parts) CHECK(p.lines <= 400);
}

TEST_CASE("parts: the piece the guarantees speak of keeps the name") {
  // Two pieces, the longer one first in the file; the only guarantee is about the shorter one.
  const std::vector<Row> rows{{"read", "all.cpp", 180, {}}, {"read_more", "all.cpp", 150, {"read"}}, {"write", "all.cpp", 120, {}}, {"write_more", "all.cpp", 100, {"write"}}};
  auto lines = [](const char* give) { return block(std::string("part all code=0123456789abcdef\n") + give); };
  auto part = [](const Division& d, const char* name) {
    const auto it = std::ranges::find(d.parts, name, &project::PartDecl::name);
    REQUIRE(it != d.parts.end());
    return base::join(it->units, " ");
  };
  CHECK(part(keep(graph(rows), lines("give all.G1 encodes(text) ev=write\n"), true), "read") == "read read_more");
  CHECK(part(keep(graph(rows), lines(""), true), "write") == "write write_more");
}
