#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/analysis/index.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/sheet.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;
using base::contains;

namespace {

std::string card(const std::string& id, const std::string& lines) { return "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  any\n" + lines; }

// io.read uses io.fse, whose part `table` has a formula and whose part `inner` has none; `fog` was never divided.
test::CodeProject toy() {
  return test::CodeProject(
      {{"words.ksl", test::words_ksl("type data \"anything\"\ntype table is=data \"what symbols are read with\"\ntype fse_table is=table \"an FSE table\"\ntype frame is=data \"a frame\"\n"
                                     "cond multithread \"several threads work on it\"\narea codec \"how symbols are coded\"\n")},
       {"io/block.ksl", "@block io\npurpose reads things\nkind    group\n"},
       {"io/fse/block.ksl", card("io.fse", "fn      build_table(n) -> int\narea    defines=codec\npart    table code=0123456789abcdef build_table\npart    inner helper\n"
                                           "give    table.G1 builds(fse_table) ev=build_table at=0123456789abcdef\ngive    table.G2 keeps(data) kind=impl ev=build_table\n")},
       {"io/fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
       {"io/fse/impl/fse.cpp", "#include \"fse.hpp\"\nint helper(int n) { return n + 1; }\nint build_table(int n) { return helper(n); }\n"},
       {"io/read/block.ksl", card("io.read", "fn      read_frame(n) -> int\ncall    io.fse:build_table\npart    frame\ngive    frame.G1 decodes(frame) @multithread src=human ev=read_frame\n"
                                             "need    frame.A1 builds(table)\nneed    frame.A2 verifies(frame)\n")},
       {"io/read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
       {"io/read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n); }\n"},
       {"fog/block.ksl", card("fog", "")},
       {"fog/impl/fog.cpp", "int lost(int n) { return n; }\n"}});
}
Book book(const test::CodeProject& p) {
  auto s = p.schema();
  auto g = analysis::build_units(s, test::CodeProject::facts(s));
  return {std::move(s), std::move(g)};
}
std::string text(Result<std::string> r) {
  REQUIRE_MESSAGE(r.has_value(), (r ? std::string() : r.error().str()));
  return *r;
}

}  // namespace

TEST_CASE("book: opened from the index it says the same as read from the files") {
  const auto p = toy();
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  const auto an = code_analyzer();
  REQUIRE((*idx)->update({false, an.get()}));
  const auto b = Book::open(**idx, an.get());
  REQUIRE(b);
  const auto by_hand = book(p);
  CHECK(overview_text(**b) == overview_text(by_hand));
  CHECK(text(card_text(**b, "io")) == text(card_text(by_hand, "io")));
  CHECK((*b)->marked() == 2);
}

TEST_CASE("book: what has a formula, what is behind, what nobody meets") {
  const auto p = toy();
  const auto s = overview_text(book(p));
  INFO(s);
  CHECK(contains(s, "2 of 4 parts have a formula"));
  CHECK(contains(s, "dictionary: 4 types, 1 conditions, 1 areas, 0 rules"));
  CHECK(contains(s, "io.fse: table carded, inner stub"));
  CHECK(contains(s, "io.read: frame human"));
  CHECK(contains(s, "not divided yet: fog"));
  CHECK(contains(s, "behind their code: io.fse:table"));
  CHECK(contains(s, "nobody meets: io.read:frame.A2 verifies(frame)"));
  const test::CodeProject none({{"fog/block.ksl", card("fog", "")}, {"fog/impl/fog.cpp", "int lost(int n) { return n; }\n"}});
  CHECK(contains(overview_text(book(none)), "no part has a formula"));
}

TEST_CASE("book: the card of a part, a block, a group, the project") {
  const auto p = toy();
  const auto b = book(p);
  auto s = text(card_text(b, "io.fse:table"));
  INFO(s);
  CHECK(contains(s, "io.fse:table carded"));
  CHECK(contains(s, "used by io.read:frame"));
  CHECK(contains(s, "G1 builds(fse_table) ev=build_table  (its code changed)"));
  CHECK(contains(s, "G2 keeps(data) kind=impl"));
  s = text(card_text(b, "io.read:frame"));
  INFO(s);
  CHECK(contains(s, "A1 builds(table) <- io.fse:table.G1"));
  CHECK(contains(s, "A2 verifies(frame) <- nobody"));
  s = text(card_text(b, "io.fse"));
  INFO(s);
  CHECK(contains(s, "builds(fse_table)"));
  CHECK_FALSE(contains(s, "keeps(data)"));
  CHECK(contains(s, "table carded"));
  CHECK(contains(s, "inner stub"));
  s = text(card_text(b, "io"));
  INFO(s);
  CHECK(contains(s, "verifies(frame)"));     // nothing inside meets it
  CHECK_FALSE(contains(s, "A1 builds"));     // met inside
  CHECK(contains(text(card_text(b, "")), "the project"));
  CHECK_FALSE(card_text(b, "io.fse:nothing").has_value());
  CHECK(contains(card_text(b, "io.fse:nothing").error().message, "io.fse:table, io.fse:inner"));
  CHECK_FALSE(card_text(b, "nowhere").has_value());
}

TEST_CASE("book: who relies on a guarantee is said before it is changed") {
  auto p = toy();
  // `other` builds a table too, so `both` rests on the two of them, `one` and `far` on io.fse alone.
  p.set("io/other/block.ksl", card("io.other", "fn      build_other(n) -> int\npart    other\ngive    other.G1 builds(fse_table) ev=build_other\n"));
  p.set("io/other/api/other.hpp", "#pragma once\nint build_other(int n);\n");
  p.set("io/other/impl/other.cpp", "#include \"other.hpp\"\nint build_other(int n) { return n; }\n");
  p.set("io/both/block.ksl", card("io.both", "fn      both(n) -> int\ncall    io.fse:build_table\ncall    io.other:build_other\npart    both\ngive    both.G1 keeps(table) ev=both\nneed    both.A1 builds(fse_table)\n"));
  p.set("io/both/api/both.hpp", "#pragma once\nint both(int n);\n");
  p.set("io/both/impl/both.cpp", "#include \"both.hpp\"\n#include \"fse.hpp\"\n#include \"other.hpp\"\nint both(int n) { return build_table(n) + build_other(n); }\n");
  p.edit("io/fse/block.ksl", "give    table.G2", "proof   table.G1 \"fse: sixteen states\"\ngive    table.G2");
  p.edit("io/read/block.ksl", "need    frame.A2 verifies(frame)\n", "need    frame.A2 verifies(frame) by=outside\ngive    frame.G2 parses(frame) rely=\"A2\"\n");
  p.set("far/block.ksl", card("far", "fn      far(n) -> int\ncall    io.read:read_frame\npart    far\ngive    far.G1 computes(data) ev=far\nneed    far.A1 decodes(frame) @multithread\n"));
  p.set("far/api/far.hpp", "#pragma once\nint far(int n);\n");
  p.set("far/impl/far.cpp", "#include \"far.hpp\"\n#include \"read.hpp\"\nint far(int n) { return read_frame(n); }\n");
  const auto b = book(p);
  auto s = text(card_text(b, "io.fse:table.G1"));
  INFO(s);
  CHECK(contains(s, "io.fse:table.G1 builds(fse_table) ev=build_table  (its code changed)\n"));
  CHECK(contains(s, "tests: fse: sixteen states\n"));
  CHECK(contains(s, "  io.read:frame.A1 builds(table)\n"));
  CHECK(contains(s, "  io.both:both.A1 builds(fse_table), io.other:other.G1 gives it too\n"));
  CHECK(contains(s, "to look at again when it changes\n  far:far.G1 computes(data)\n  io.read:frame.G1 decodes(frame) @multithread\n"));
  CHECK_FALSE(contains(s, "io.read:frame.G2"));  // it rests on something else
  CHECK_FALSE(contains(s, "io.both:both.G1"));   // the other one still gives it
  s = text(card_text(b, "io.fse:table.G1, io.other:other.G1"));
  INFO(s);
  CHECK(contains(s, "io.other:other.G1 builds(fse_table)"));
  CHECK(contains(s, "  io.both:both.G1 keeps(table)\n"));  // with both of them gone
  CHECK_FALSE(contains(s, "gives it too"));
  CHECK(contains(text(card_text(b, "io.fse:table.G2")), "no need is met by it, nothing rests on it\n"));
  CHECK(contains(card_text(b, "io.fse:table.G9").error().message, "io.fse:table has G1, G2"));
  CHECK(contains(card_text(b, "io.fse:nothing.G1").error().message, "io.fse:table, io.fse:inner"));
  CHECK_FALSE(card_text(b, "io.fse:table.G1 io.read:frame").has_value());  // a guarantee and a part
}

TEST_CASE("book: why a part or a block answers a task, and why another one does not") {
  const auto p = toy();
  const auto b = book(p);
  const char* task = "change: builds(table); reads(frame)";
  auto s = text(find_text(b, task, {.why = "io.fse:table"}));
  INFO(s);
  CHECK(contains(s, "io.fse:table"));
  CHECK(contains(s, "builds(table): G1 builds(fse_table)"));
  CHECK_FALSE(contains(s, "io.read:frame"));  // only what was asked about
  s = text(find_text(b, task, {.why = "io.fse"}));
  INFO(s);
  CHECK(contains(s, "io.fse:table"));
  CHECK(contains(s, "io.fse:inner: it has no formula yet"));
  CHECK(contains(find_text(b, task, {.why = "nowhere"}).error().message, "nowhere"));
}

TEST_CASE("book: a task typed as claims or as JSON finds the part") {
  const auto p = toy();
  const auto b = book(p);
  const auto s = text(find_text(b, "change: builds(table)"));
  INFO(s);
  CHECK(contains(s, "table"));
  CHECK(contains(s, "behind its code"));
  const auto j = text(find_text(b, R"js({"schema": "karkas.spec.task/1.1", "kind": "repair", "need": [{"claim": "decodes(frame)", "when": ["multithread"]}]})js", {.json = true}));
  CHECK(nlohmann::json::parse(j)["ranking"][0]["block"] == "io.read:frame");
  CHECK_FALSE(find_text(b, "change: builds(tabel)").has_value());
  CHECK(contains(find_text(b, "change: builds(tabel)").error().message, "tabel"));
  CHECK_FALSE(find_text(b, "change: builds(").has_value());
  CHECK_FALSE(find_text(b, "{broken").has_value());
  CHECK_FALSE(find_text(b, "change: builds(table)", {.profile = "v9"}).has_value());
}

TEST_CASE("book: the slice of a part by its name, of a block that is one part by the block") {
  const auto p = toy();
  const auto b = book(p);
  CHECK(contains(text(slice_text(b, "io.read")), "int read_frame(int n) { return build_table(n); }"));
  CHECK_FALSE(slice_text(b, "io.fse").has_value());  // two parts
  CHECK(contains(slice_text(b, "io.fse").error().message, "io.fse:inner"));
}

TEST_CASE("book: the words, all or about something") {
  const auto p = toy();
  const auto b = book(p);
  const auto all = words_text(b.schema().words);
  INFO(all);
  CHECK(contains(all, "builds(out)"));
  CHECK(contains(all, "fse_table is=table \"an FSE table\""));
  CHECK(contains(all, "multithread"));
  CHECK(contains(all, "codec"));
  const auto some = words_text(b.schema().words, "fse");
  INFO(some);
  CHECK(contains(some, "fse_table"));
  CHECK(contains(some, "table is=data"));  // what it is a kind of
  CHECK_FALSE(contains(some, "frame"));
  CHECK_FALSE(contains(some, "builds("));
  auto q = toy();
  q.edit("words.ksl", "type frame is=data \"a frame\"\n", "type frame is=data \"a frame\"\ntype magic of=frame \"the first bytes\"\n");
  const auto magic = words_text(book(q).schema().words, "first bytes");
  INFO(magic);
  CHECK(contains(magic, "magic of=frame"));
  CHECK(contains(magic, "frame is=data"));  // what it is a part of
}

TEST_CASE("book: the sheet of a block has its parts, where a guarantee stands and what its words mean") {
  auto p = toy();
  p.edit("io/fse/block.ksl", "ev=build_table\n", "ev=build_table doubt=\"not for zero\"\nproof   table.G1 \"tables are built\"\n");
  const auto b = book(p);
  const auto s = sheet_of(b, "io.fse");
  CHECK(s.leaf);
  CHECK(s.all == 2);
  CHECK(s.marked == 1);
  CHECK(s.stale == std::vector<std::string>{"io.fse:table"});
  REQUIRE(s.parts.size() == 2);
  const auto& table = s.parts[0];
  CHECK(table.id == "io.fse:table");
  CHECK(table.state == "carded");
  CHECK(table.functions == std::vector<std::string>{"build_table"});
  CHECK(table.behind);  // the code no guarantee speaks of is other than when the formula was written
  CHECK_FALSE(s.parts[1].behind);
  REQUIRE(table.gives.size() == 2);
  const auto& g = table.gives[0];
  CHECK(g.ref == "io.fse:table.G1");
  CHECK(g.claim == "builds(fse_table)");
  CHECK(contains(g.means, "fse_table: an FSE table"));
  CHECK(contains(g.means, "builds(out): "));
  CHECK(g.behind);  // the hash on the card is of other code
  CHECK_FALSE(g.inner);
  CHECK(g.tests == std::vector<std::string>{"tables are built"});
  REQUIRE(g.evidence.size() == 1);
  CHECK(g.evidence[0].function == "build_table");
  CHECK(g.evidence[0].path == "blocks/io/fse/impl/fse.cpp");
  CHECK(g.evidence[0].line == 3);
  CHECK(table.gives[1].inner);
  CHECK(table.gives[1].doubt == "not for zero");
  CHECK(s.parts[1].state == "stub");

  const auto read = sheet_of(b, "io.read");
  REQUIRE(read.parts.size() == 1);
  REQUIRE(read.parts[0].needs.size() == 2);
  CHECK(read.parts[0].needs[0].by == "io.fse:table.G1");
  CHECK_FALSE(read.parts[0].needs[0].open);
}

TEST_CASE("book: the sheet of a group is what the outside may rely on") {
  auto p = toy();
  CHECK(sheet_of(book(p), "io").gives.size() == 2);  // nobody uses it yet: all it offers, without what is for its own blocks only
  p.edit("fog/block.ksl", "thread  any\n", "thread  any\ncall    io.read:read_frame\n");
  p.set("fog/impl/fog.cpp", "#include \"read.hpp\"\nint lost(int n) { return read_frame(n); }\n");
  const auto b = book(p);
  const auto s = sheet_of(b, "io");
  CHECK_FALSE(s.leaf);
  CHECK(s.parts.empty());
  CHECK(s.all == 3);
  CHECK(s.marked == 2);
  REQUIRE(s.gives.size() == 1);
  CHECK(s.gives[0].ref == "io.read:frame.G1");
  CHECK(s.gives[0].trust == "human");
  REQUIRE(s.needs.size() == 1);
  CHECK(s.needs[0].claim == "verifies(frame)");
  CHECK(sheet_of(b, "").all == 4);
  CHECK(sheet_of(b, "").stale == std::vector<std::string>{"io.fse:table"});
  CHECK(sheet_of(b, "nobody").all == 0);
}
