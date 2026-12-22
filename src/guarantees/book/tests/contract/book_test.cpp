#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>

#include "kk/analysis/index.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/change.hpp"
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
}
