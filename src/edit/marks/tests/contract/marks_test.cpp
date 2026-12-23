#include <doctest/doctest.h>

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/project/ksl.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using edit::FormulaDraft;
using edit::Marks;
using edit::Says;
using nlohmann::json;

namespace {

std::string card(const std::string& id, const std::string& lines) { return "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  any\n" + lines; }

// read calls fse; fse has one part, `table`.
struct Lib {
  Lib() : p({{"words.ksl", test::words_ksl("type table\ntype frame\ntype order\ncond multithread\n")},
             {"fse/block.ksl", card("fse", "fn      build_table(n) -> int\npart    table\n")},
             {"fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
             {"fse/impl/fse.cpp", "#include \"fse.hpp\"\nint helper(int n) { return n + 1; }\nint sort_table(int n) { return n * 2; }\nint build_table(int n) { return helper(sort_table(n)); }\n"},
             {"read/block.ksl", card("read", "call    fse:build_table\npart    frame\ngive    frame.G1 decodes(frame)\nneed    frame.A1 builds(table)\n")},
             {"read/impl/read.cpp", "#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n); }\n"}}) {}
  [[nodiscard]] Marks marks() const {
    auto s = p.schema();
    auto g = analysis::build_units(s, test::CodeProject::facts(s));
    return {std::move(s), std::move(g)};
  }
  [[nodiscard]] std::string text(const std::string& path) const { return test::read(p.path() / path); }
  // The line of the card that starts with this, without its hashes.
  [[nodiscard]] std::string line(const std::string& block, const std::string& start) const {
    for (const auto& l : base::split(text("blocks/" + block + "/block.ksl"), '\n')) {
      const auto words = base::split_ws(l);
      std::vector<std::string> kept;
      for (const auto& w : words) {
        if (!w.starts_with("at=") && !w.starts_with("code=")) kept.push_back(w);
      }
      if (auto t = base::join(kept, " "); t.starts_with(start)) return t;
    }
    return {};
  }
  test::CodeProject p;
};

FormulaDraft draft(const char* j) {
  auto d = edit::draft_from_json(json::parse(j));
  REQUIRE_MESSAGE(d.has_value(), (d ? std::string() : d.error().message));
  return *d;
}
edit::MarkResult ok(Result<edit::MarkResult> r) {
  REQUIRE_MESSAGE(r.has_value(), (r ? std::string() : r.error().str()));
  CHECK_MESSAGE(r->problems.empty(), base::join(r->problems, "\n"));
  return *r;
}
std::string problems(Result<edit::MarkResult> r) {
  REQUIRE_MESSAGE(r.has_value(), (r ? std::string() : r.error().str()));
  return base::join(r->problems, "\n");
}
constexpr const char* kFirst = R"js({"gives": [{"claim": "builds(table)", "evidence": ["build_table"]}, {"claim": "keeps(order) @multithread", "inner": true, "evidence": "sort_table", "rely": "G1"}]})js";

}  // namespace

TEST_CASE("marks: a formula goes to the card with the hashes of its code") {
  const Lib l;
  auto m = l.marks();
  const auto r = ok(m.write_formula("fse:table", draft(kFirst)));
  CHECK(base::join(r.added, " ") == "G1 G2");
  CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) ev=build_table");
  CHECK(l.line("fse", "give table.G2") == "give table.G2 keeps(order) @multithread kind=impl ev=sort_table rely=G1");
  CHECK(base::contains(l.text("blocks/fse/block.ksl"), "part    table code="));
  CHECK(guarantees::behind(m.assembly()).empty());
  CHECK(guarantees::behind(l.marks().assembly()).empty());  // read again from the disk
  // Who needed it has it now.
  CHECK(m.assembly().support[0].met == guarantees::Met::Given);
}

TEST_CASE("marks: identifiers stay with their claims and are not given twice while somebody names them") {
  const Lib l;
  auto m = l.marks();
  ok(m.write_formula("fse:table", draft(kFirst)));
  ok(m.write_formula("read:frame", draft(R"js({"gives": [{"claim": "decodes(frame)", "evidence": ["read_frame"]}], "needs": [{"claim": "builds(table)"}, {"claim": "keeps(order)", "by": "fse:table.G5"}]})js")));
  const auto r = ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "verifies(table)", "evidence": ["helper"]}, {"claim": "keeps(order) @multithread", "inner": true, "evidence": ["sort_table"]}]})js")));
  CHECK(base::join(r.added, " ") == "G6");  // G1 left, G2 stays, G5 is spoken for
  CHECK(base::join(r.gone, " ") == "G1");
  CHECK(l.line("fse", "give table.G2") == "give table.G2 keeps(order) @multithread kind=impl ev=sort_table");
  CHECK(l.line("fse", "give table.G6") == "give table.G6 verifies(table) ev=helper");
  // The needs of read: one has nobody any more.
  REQUIRE(r.delta.open.size() == 1);
  CHECK(r.delta.open[0].ref == "read:frame.A1");
  CHECK(r.delta.open[0].was == "fse:table.G1");
}

TEST_CASE("marks: a wrong formula writes nothing and every problem is named") {
  const Lib l;
  auto m = l.marks();
  const auto before = l.text("blocks/fse/block.ksl"), words = l.text("words.ksl");
  const auto text = problems(m.write_formula("fse:table", draft(R"js({"gives": [
      {"claim": "makes(table)", "evidence": ["build_table"]}, {"claim": "builds(tabel)", "evidence": ["build_table"]}, {"claim": "builds(table", "evidence": ["build_table"]},
      {"claim": "keeps(order)", "evidence": ["nowhere"]}, {"claim": "keeps(frame)"}, {"claim": "verifies(table)", "evidence": ["helper"], "rely": "A7"}],
      "needs": [{"claim": "keeps(order)", "by": "nothing.at_all"}],
      "words": [{"name": "order", "kind": "cond", "text": "x"}]})js")));
  INFO(text);
  CHECK(base::contains(text, "makes"));
  CHECK(base::contains(text, "'tabel'"));
  CHECK(base::contains(text, "table"));                    // the word it looks like
  CHECK(base::contains(text, "nowhere"));
  CHECK(base::contains(text, "keeps(frame)"));             // no evidence
  CHECK(base::contains(text, "A7"));
  CHECK(base::contains(text, "nothing.at_all"));
  CHECK(base::contains(text, "order"));                    // a type already
  CHECK(l.text("blocks/fse/block.ksl") == before);
  CHECK(l.text("words.ksl") == words);
  CHECK(m.assembly().parts[0].gives.empty());
  CHECK(base::contains(problems(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "keeps(order)", "inner": true, "evidence": ["sort_table"]}]})js"))), "read"));  // read uses it, and nothing is said to it
  CHECK_FALSE(m.write_formula("fse:nothing", draft(kFirst)).has_value());
  // Identifiers are labels while the card has none, afterwards they name its lines.
  ok(m.write_formula("fse:table", draft(R"js({"gives": [{"id": "G1", "claim": "builds(table)", "evidence": ["build_table"]}]})js")));
  CHECK(base::contains(problems(m.write_formula("fse:table", draft(R"js({"gives": [{"id": "G9", "claim": "keeps(table)", "evidence": ["helper"]}]})js"))), "G9"));
  CHECK(base::contains(problems(m.write_formula("fse:table", draft(R"js({"whole": false, "holds": ["G8"], "gone": ["A2"]})js"))), "A2"));
}

TEST_CASE("marks: new words that are used go to the dictionary") {
  const Lib l;
  auto m = l.marks();
  const auto r = ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(fse_table)", "evidence": ["build_table"]}, {"claim": "keeps(order) @multi_block", "evidence": ["sort_table"]}],
      "words": [{"name": "fse_table", "kind": "type", "is": "entropy_table", "text": "the table a symbol is read with"}, {"name": "entropy_table", "is": ["table"], "text": "any table of a coder"},
                {"name": "multi_block", "kind": "cond", "not": "single_block", "text": "the data spans several blocks"}, {"name": "single_block", "kind": "cond", "text": "one block"},
                {"name": "never_used", "kind": "type", "text": "nobody asks"}]})js")));
  CHECK(base::join(r.words, " ") == "entropy_table fse_table multi_block single_block");
  const auto words = l.text("words.ksl");
  CHECK(base::contains(words, "type    fse_table is=entropy_table \"the table a symbol is read with\""));
  CHECK(base::contains(words, "cond    multi_block not=single_block"));
  CHECK_FALSE(base::contains(words, "never_used"));
  CHECK(m.assembly().support[0].met == guarantees::Met::Given);  // builds(fse_table) is a builds(table)
  // Areas are words too.
  ok(m.write_formula("fse:table", draft(R"js({"whole": false, "defines": ["codec"], "words": [{"name": "codec", "kind": "area", "text": "how symbols are coded"}, {"name": "cli", "kind": "area", "text": "nobody asks"}]})js")));
  CHECK(l.line("fse", "area") == "area defines=codec");
  CHECK(base::contains(l.text("words.ksl"), "area    codec \"how symbols are coded\""));
  CHECK_FALSE(base::contains(l.text("words.ksl"), "cli"));
  CHECK(base::contains(problems(m.write_formula("fse:table", draft(R"js({"whole": false, "implements": ["nowhere"]})js"))), "nowhere"));
  // A project without a dictionary gets one.
  Lib n;
  std::filesystem::remove(n.p.path() / "words.ksl");
  n.p.set("read/block.ksl", card("read", "call    fse:build_table\n"));
  auto k = n.marks();
  ok(k.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(table)", "evidence": ["build_table"]}], "words": [{"name": "table", "text": "a table"}]})js")));
  CHECK(n.text("words.ksl") == "@words toy\ntype    table \"a table\"\n");
}

TEST_CASE("marks: after a change only what is behind has to be spoken of") {
  Lib l;
  {
    auto m = l.marks();
    ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(table)", "evidence": ["build_table"]}, {"claim": "keeps(order)", "evidence": ["sort_table"]}, {"claim": "verifies(table)", "evidence": ["helper"]}]})js")));
    ok(m.still_holds("fse:table", {}, Says::Human));
  }
  CHECK(l.line("fse", "give table.G2") == "give table.G2 keeps(order) src=human ev=sort_table");
  l.p.edit("fse/impl/fse.cpp", "n * 2", "n * 3");
  l.p.edit("fse/impl/fse.cpp", "n + 1", "n + 2");
  auto m = l.marks();
  const auto text = problems(m.write_formula("fse:table", draft(R"js({"whole": false, "holds": ["G2"]})js")));
  CHECK(base::contains(text, "G3"));  // its evidence changed too, nothing was said of it
  CHECK_FALSE(base::contains(text, "G1"));
  const auto r = ok(m.write_formula("fse:table", draft(R"js({"whole": false, "holds": ["G2"], "gives": [{"id": "G3", "claim": "verifies(table) @multithread"}]})js")));
  CHECK(base::join(r.changed, " ") == "G2 G3");
  CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) src=human ev=build_table");  // nobody touched it
  CHECK(l.line("fse", "give table.G2") == "give table.G2 keeps(order) ev=sort_table");               // a model says so now, not the human
  CHECK(l.line("fse", "give table.G3") == "give table.G3 verifies(table) @multithread ev=helper");
  CHECK(guarantees::behind(m.assembly()).empty());
  l.p.edit("fse/impl/fse.cpp", "n * 3", "n * 4");
  auto k = l.marks();
  ok(k.write_formula("fse:table", draft(R"js({"whole": false, "gone": ["G2"]})js")));
  CHECK(l.line("fse", "give table.G2") == "");
}

TEST_CASE("marks: a guarantee said again as it was is said to hold") {
  Lib l;
  {
    auto m = l.marks();
    ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(table) @multithread", "evidence": ["build_table"]}]})js")));
  }
  l.p.edit("fse/impl/fse.cpp", "return helper(", "return 1 * helper(");
  {
    auto m = l.marks();
    REQUIRE(guarantees::behind(m.assembly()).size() == 1);
    CHECK(base::join(ok(m.write_formula("fse:table", draft(R"js({"whole": false, "gives": [{"claim": "builds( table )@multithread", "evidence": ["build_table"]}]})js"))).changed, " ") == "G1");
    CHECK(guarantees::behind(m.assembly()).empty());
  }
  l.p.edit("fse/impl/fse.cpp", "return 1 * helper(", "return 2 * helper(");
  auto m = l.marks();
  REQUIRE(guarantees::behind(m.assembly()).size() == 1);
  ok(m.write_formula("fse:table", draft(R"js({"whole": false, "gives": [{"id": "G1", "claim": "builds(table) @multithread"}]})js")));
  CHECK(guarantees::behind(m.assembly()).empty());
}

TEST_CASE("marks: whoever says that it still holds") {
  Lib l;
  {
    auto m = l.marks();
    ok(m.write_formula("fse:table", draft(kFirst)));
    REQUIRE(m.add_proof("fse:table.G1", "fse: the table is built"));
    REQUIRE(m.add_proof("fse:table.G1", "fse: the table is built"));  // once is enough
    REQUIRE(m.set_kill("fse:table.G1", 0.75, 0.75));
  }
  CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) src=test ev=build_table kill=0.75");
  CHECK(l.line("fse", "proof") == "proof table.G1 \"fse: the table is built\"");
  l.p.edit("fse/impl/fse.cpp", "return helper(", "return 1 * helper(");
  {
    auto m = l.marks();
    CHECK(guarantees::behind(m.assembly()).size() == 1);
    ok(m.still_holds("fse:table", {"G1"}, Says::Test));
    CHECK(guarantees::behind(m.assembly()).empty());
  }
  CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) src=test ev=build_table");  // the mutants were of other code
  l.p.edit("fse/impl/fse.cpp", "return 1 * helper(", "return 2 * helper(");
  {
    auto m = l.marks();
    ok(m.still_holds("fse:table", {}, Says::Code));
    CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) ev=build_table");
    REQUIRE(m.set_kill("fse:table.G1", 0.3, 0.9));  // the other tests notice the rest
    CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) src=test ev=build_table kill=0.30");
    REQUIRE(m.set_kill("fse:table.G1", 0.3, 0.6));
    CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) ev=build_table kill=0.30");
    CHECK_FALSE(m.set_kill("fse:table.G7", 0.3, 0.3).has_value());
    CHECK(base::contains(problems(m.still_holds("fse:table", {"G7"}, Says::Code)), "G7"));
  }
}

TEST_CASE("marks: a formula is forgotten, the part, its words and what others say stay (ADR 0097)") {
  const Lib l;
  auto m = l.marks();
  ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(table) @odd", "evidence": ["build_table"]}], "words": [{"name": "odd", "kind": "cond", "text": "x"}, {"name": "layout", "kind": "area", "text": "x"}], "defines": ["layout"]})js")));
  REQUIRE(m.add_proof("fse:table.G1", "fse: the table is built"));
  const auto words = l.text("words.ksl");
  CHECK(base::contains(words, "odd"));
  CHECK(l.line("fse", "area") == "area defines=layout");
  REQUIRE(m.forget("fse:table"));
  CHECK(l.line("fse", "part") == "part table");
  for (const auto* gone : {"give", "need", "proof", "area", "part    table code="}) CHECK_FALSE(base::contains(l.text("blocks/fse/block.ksl"), gone));
  CHECK(l.text("words.ksl") == words);
  CHECK(l.line("read", "give frame.G1") == "give frame.G1 decodes(frame)");
  CHECK(guarantees::behind(m.assembly()).empty());  // it has none, that is not behind
  CHECK_FALSE(m.forget("fse:nothing").has_value());
  // Written again it begins at the first number.
  CHECK(base::join(ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(table)", "evidence": ["build_table"]}]})js"))).added, " ") == "G1");
}

TEST_CASE("marks: a leaf is divided on its card, formulas stay with their parts") {
  Lib l;
  std::string big = "#include \"fse.hpp\"\n";
  for (int i = 0; i < 12; ++i) {
    big += "int step_" + std::to_string(i) + "(int n) {\n";
    for (int k = 0; k < 48; ++k) big += "  n += " + std::to_string(i * 100 + k) + ";\n";
    big += "  return " + (i % 6 == 0 ? std::string("n") : "step_" + std::to_string(i - i % 6) + "(n)") + ";\n}\n";
  }
  l.p.set("fse/impl/big.cpp", big);
  auto m = l.marks();
  ok(m.write_formula("fse:table", draft(kFirst)));
  const auto d = m.divide("fse");
  REQUIRE(d.has_value());
  CHECK(d->parts.size() == 2);
  CHECK(l.line("fse", "part table").starts_with("part table"));
  CHECK(l.line("fse", "give table.G1") == "give table.G1 builds(table) ev=build_table");
  CHECK(guarantees::behind(m.assembly()).empty());  // functions left the part, nothing changed under its guarantees
  CHECK(m.assembly().find("fse", d->parts[1].name).has_value());
  const auto before = l.text("blocks/fse/block.ksl");
  REQUIRE(m.divide("fse").has_value());
  CHECK(l.text("blocks/fse/block.ksl") == before);
  // A block nobody divided yet.
  l.p.set("read/block.ksl", card("read", "call    fse:build_table\n"));
  auto k = l.marks();
  REQUIRE(k.divide("read").has_value());
  CHECK(l.line("read", "part") == "part read");
  CHECK_FALSE(k.divide("nothing").has_value());
}

TEST_CASE("marks: a new name of a function is carried to the cards") {
  Lib l;
  l.p.set("fse/block.ksl", card("fse", "fn      build_table(n) -> int\npart    table build_table helper\npart    order sort_table\n"));
  {
    auto m = l.marks();
    ok(m.write_formula("fse:order", draft(R"js({"gives": [{"claim": "keeps(order)", "evidence": ["sort_table"]}]})js")));
  }
  l.p.edit("fse/impl/fse.cpp", "int sort_table(int n)", "int order_table(int n)");
  l.p.edit("fse/impl/fse.cpp", "helper(sort_table(n))", "helper(order_table(n))");
  auto m = l.marks();
  const auto r = m.carry_renames();
  REQUIRE(r.has_value());
  REQUIRE(r->size() == 1);
  CHECK(l.line("fse", "part order") == "part order order_table");
  CHECK(l.line("fse", "give order.G1") == "give order.G1 keeps(order) ev=order_table");
  CHECK(guarantees::behind(m.assembly()).empty());
}

TEST_CASE("marks: a guarantee whose part is gone from the card does not stop a rename") {
  Lib l;
  l.p.set("fse/block.ksl", card("fse", "fn      build_table(n) -> int\npart    table build_table helper\npart    order sort_table\ngive    ghost.G1 keeps(order) ev=sort_table\n"));
  {
    auto m = l.marks();
    ok(m.write_formula("fse:order", draft(R"js({"gives": [{"claim": "keeps(order)", "evidence": ["sort_table"]}]})js")));
  }
  l.p.edit("fse/impl/fse.cpp", "int sort_table(int n)", "int order_table(int n)");
  l.p.edit("fse/impl/fse.cpp", "helper(sort_table(n))", "helper(order_table(n))");
  auto m = l.marks();
  const auto r = m.carry_renames();
  REQUIRE(r.has_value());
  REQUIRE(r->size() == 1);
  CHECK(l.line("fse", "give order.G1") == "give order.G1 keeps(order) ev=order_table");
  CHECK(l.line("fse", "give ghost.G1") == "give ghost.G1 keeps(order) ev=order_table");
}

TEST_CASE("marks: a card somebody changed meanwhile is read again") {
  const Lib l;
  auto m = l.marks();
  test::write(l.p.path() / "blocks/fse/block.ksl", card("fse", "fn      build_table(n) -> int\npart    table\ninv     written by a human\n"));
  ok(m.write_formula("fse:table", draft(kFirst)));
  CHECK(base::contains(l.text("blocks/fse/block.ksl"), "written by a human"));
}

TEST_CASE("marks: a guarantee rests on what it names, by identifier or by the claim") {
  const Lib l;
  auto m = l.marks();
  ok(m.write_formula("fse:table", draft(kFirst)));
  ok(m.write_formula("read:frame", draft(R"js({"gives": [{"claim": "decodes(frame)", "evidence": ["read_frame"], "rely": "builds(table) & (keeps(order) @multithread | A1)"}, {"claim": "verifies(frame)", "evidence": ["read_frame"], "rely": "decodes(frame)"}],
      "needs": [{"claim": "keeps(order) when multithread"}, {"claim": "builds(table)"}]})js")));
  CHECK(l.line("read", "need frame.A1") == "need frame.A1 builds(table)");
  CHECK(l.line("read", "need frame.A2") == "need frame.A2 keeps(order) @multithread");
  CHECK(l.line("read", "give frame.G1") == "give frame.G1 decodes(frame) ev=read_frame rely=\"A1 & (A2 | A1)\"");
  CHECK(l.line("read", "give frame.G2") == "give frame.G2 verifies(frame) ev=read_frame rely=G1");
}

TEST_CASE("marks: formulas as cards of JSON, there and back") {
  const Lib l;
  auto m = l.marks();
  ok(m.write_formula("fse:table", draft(kFirst)));
  const auto j = edit::cards_to_json(m.assembly());
  REQUIRE(j.is_array());
  REQUIRE(j.size() == 2);
  CHECK(j[0]["schema"] == "karkas.spec.card/1.1");
  CHECK(j[0]["block"] == "fse:table");
  CHECK(j[0]["provides"][0]["claim"] == "builds(table)");
  CHECK(j[0]["provides"][0]["kind"] == "requirement");
  CHECK(j[0]["provides"][0]["evidence"][0] == "blocks/fse/impl/fse.cpp:4-4");
  CHECK(j[0]["provides"][1]["when"][0] == "multithread");
  CHECK(j[0]["provides"][1]["kind"] == "impl");
  CHECK(j[1]["assumes"][0]["claim"] == "builds(table)");
  CHECK(j[0]["state"] == "carded");

  const Lib n;
  auto k = n.marks();
  const auto r = edit::import_cards(k, json::parse(R"js({"concepts": {"fse_table": {"kind": "type", "is_a": ["table"], "desc": "read a symbol with it"}}, "cards": [
      {"block": "fse", "provides": [{"id": "G1", "claim": "builds(fse_table)", "when": ["multithread"], "kind": "requirement", "evidence": ["blocks/fse/impl/fse.cpp:4"]},
                                    {"id": "G4", "claim": "keeps(order)", "kind": "impl", "evidence": ["blocks/fse/impl/fse.cpp:2-3"]},
                                    {"id": "G5", "claim": "verifies(table)", "evidence": ["build_table"]}]},
      {"block": "read:frame", "provides": [{"claim": "decodes(nothing)", "evidence": ["read_frame"]}]},
      {"block": "gone", "provides": []}]})js"));
  CHECK(base::join(r.written, " ") == "fse:table");
  REQUIRE(r.problems.size() == 2);
  CHECK(base::contains(r.problems[0], "read:frame"));
  CHECK(base::contains(r.problems[0], "nothing"));
  CHECK(base::contains(r.problems[1], "gone"));
  CHECK(n.line("fse", "give table.G1") == "give table.G1 builds(fse_table) @multithread ev=build_table");
  CHECK(n.line("fse", "give table.G2") == "give table.G2 keeps(order) kind=impl ev=helper,sort_table");
  CHECK_FALSE(edit::import_cards(k, json::parse("[]")).problems.empty());
}

TEST_CASE("marks: what was exported comes back without a change, a card that says nothing is passed over") {
  Lib l;
  auto m = l.marks();
  ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(table)", "evidence": ["sort_table", "build_table"]}]})js")));
  ok(m.still_holds("fse:table", {"G1"}, Says::Human));
  l.p.set("bare/block.ksl", card("bare", "call    fse:build_table\n"));
  l.p.set("bare/impl/bare.cpp", "#include \"fse.hpp\"\nint bare(int n) { return build_table(n); }\n");
  auto k = l.marks();
  const auto before = l.text("blocks/fse/block.ksl");
  CHECK(base::contains(before, "src=human ev=sort_table,build_table"));
  const auto r = edit::import_cards(k, edit::cards_to_json(k.assembly()));
  CHECK(base::join(r.written, " ") == "fse:table");
  CHECK_FALSE(base::contains(base::join(r.problems, "\n"), "bare"));
  CHECK(l.text("blocks/fse/block.ksl") == before);
}

TEST_CASE("marks: a card read elsewhere relies on the same claims, whatever numbers they get there") {
  const Lib l;
  auto m = l.marks();
  const auto r = edit::import_cards(m, json::parse(R"js([{"block": "fse:table", "provides": [
        {"id": "G2", "claim": "keeps(order)", "when": ["multithread"], "kind": "impl", "evidence": ["sort_table"]},
        {"id": "G4", "claim": "builds(table)", "evidence": ["build_table"], "rely": "G2 & (A3 | A2)"}],
      "assumes": [{"id": "A2", "claim": "decodes(frame)"}, {"id": "A3", "claim": "decodes(table)", "when": ["multithread"]}]}])js"));
  CHECK_MESSAGE(r.problems.empty(), base::join(r.problems, "\n"));
  CHECK(l.line("fse", "need table.A1") == "need table.A1 decodes(frame)");
  CHECK(l.line("fse", "need table.A2") == "need table.A2 decodes(table) @multithread");
  CHECK(l.line("fse", "give table.G2") == "give table.G2 builds(table) ev=build_table rely=\"G1 & (A2 | A1)\"");
}

TEST_CASE("marks: what is only held changes no file") {
  const Lib l;
  const auto card_before = l.text("blocks/fse/block.ksl"), words_before = l.text("words.ksl");
  auto s = l.p.schema();
  auto g = analysis::build_units(s, test::CodeProject::facts(s));
  Marks m(std::move(s), std::move(g), Marks::Disk::Hold);
  ok(m.write_formula("fse:table", draft(R"js({"gives": [{"claim": "builds(fse_table)", "evidence": ["build_table"]}], "words": [{"name": "fse_table", "is": "table", "text": "t"}]})js")));
  ok(m.still_holds("fse:table", {}, Says::Human));
  CHECK(m.assembly().parts[*m.assembly().find("fse:table")].gives.at(0)->trust == "human");
  CHECK(l.text("blocks/fse/block.ksl") == card_before);
  CHECK(l.text("words.ksl") == words_before);
}

TEST_CASE("marks: drafts as a model writes them") {
  CHECK_FALSE(edit::draft_from_json(json::parse("[]")).has_value());
  CHECK_FALSE(edit::draft_from_json(json::parse(R"js({"gives": [{"id": "G1"}]})js")).has_value());
  CHECK_FALSE(edit::draft_from_json(json::parse(R"js({"words": [{"kind": "type"}]})js")).has_value());
  CHECK_FALSE(edit::draft_from_json(json::parse(R"js({"words": [{"name": "x", "kind": "verb", "text": "y"}]})js")).has_value());
  const auto d = draft(R"js({"gives": [{"claim": "a(b)", "evidence": "f, g"}], "needs": ["c(d)", {"claim": "e(f)", "by": "outside"}], "holds": "G1", "whole": false})js");
  CHECK(base::join(d.gives[0].evidence, "|") == "f|g");
  CHECK(d.needs[0].claim == "c(d)");
  CHECK(d.needs[1].by == "outside");
  CHECK(base::join(d.holds, "|") == "G1");
  CHECK_FALSE(d.whole);
}
