// Lessons for a model of one's own (docs/adr/0097): the formulas that are there, each with the question it answers.
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/agents/marking_options.hpp"
#include "kk/base/text.hpp"
#include "kk/models/provider.hpp"
#include "kk/test/json_schema.hpp"
#include "kk/test/small_lib.hpp"

using namespace kk;
using namespace kk::test;
using base::contains;

namespace {

struct School : Lib {
  School() {
    cfg.models["cheap"].provider = "openai_compat";
    cfg.models["cheap"].answers = "schema";
  }
  std::string lessons(agents::LessonOptions o = {.trust = "code"}) {
    o.file = (d / "out" / "lessons.jsonl").string();
    std::filesystem::remove(o.file);
    auto r = start().lessons(o);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return *r;
  }
  [[nodiscard]] std::vector<json> written() const {
    std::vector<json> out;
    if (!std::filesystem::exists(d / "out" / "lessons.jsonl")) return out;
    for (const auto& line : base::split(read(d / "out" / "lessons.jsonl"), '\n')) out.push_back(json::parse(line));
    return out;
  }
};

json word(const std::string& name, json more = json::object()) {
  more["name"] = name;
  if (!more.contains("kind")) more["kind"] = "type";
  more["text"] = "what " + name + " means";
  return more;
}

std::string line_of(const std::string& text, const std::string& head) {
  const auto at = text.find(head);
  REQUIRE(at != std::string::npos);
  return text.substr(at, text.find('\n', at) - at);
}

json answer_of(const json& lesson) { return json::parse(lesson["messages"].back()["content"].get<std::string>()); }

}  // namespace

TEST_CASE("lessons: each is the question the marker was asked, word for word, with the formula it gave, and a model that knows them writes the project again (ADR 0097)") {
  // The dictionary lacks the words of the formulas; the marker brings them.
  const auto dictionary = words_ksl("type colour\ntype shade is=colour\n");
  const std::vector<json> answers = {
      {{"gives", {{{"claim", "builds(table) @whole"}, {"evidence", {"build_table"}}}, {{"claim", "keeps(order)"}, {"evidence", {"sort_table"}}, {"inner", true}}}},
       {"words", {word("order"), word("part_of_all"), word("table", {{"of", {"part_of_all"}}}), word("whole", {{"kind", "cond"}})}}},
      {{"gives", {{{"claim", "decodes(frame)"}, {"evidence", {"read_frame"}}, {"rely", "A2 & A1"}, {"doubt", "it reads one too few"}}}},
       {"needs", {{{"claim", "builds(table)"}}, {{"claim", "reads(file)"}, {"by", "outside"}}}},
       {"words", {word("file"), word("frame")}}},
      {{"needs", {{{"claim", "decodes(frame)"}}}}}};
  School g;
  write(g.d / "words.ksl", dictionary);
  g.formula(answers[0]);
  g.formula(answers[1]);
  g.formula(answers[2]);
  (void)g.marked();
  REQUIRE(g.model.calls.size() == 3);
  const auto calls = g.model.calls;
  const auto text = g.lessons();
  INFO(text);
  const auto lessons = g.written();
  REQUIRE(lessons.size() == 3);
  CHECK(contains(text, "3 lessons in"));
  for (std::size_t i = 0; i < 3; ++i) {
    CAPTURE(i);
    const auto sent = json::parse(models::OpenAICompatProvider::request_json(calls[i].req));
    const auto& said = lessons[i]["messages"];
    REQUIRE(sent["messages"].size() == 2);
    REQUIRE(said.size() == 3);
    CHECK(said[0] == sent["messages"][0]);
    CHECK(said[1] == sent["messages"][1]);
    CHECK(said[2]["role"] == "assistant");
    CHECK(answer_of(lessons[i]) == answers[i]);
    CHECK(misfit(sent["response_format"]["json_schema"]["schema"], answer_of(lessons[i])) == "");
  }
  CHECK(lessons[0]["karkas"]["part"] == "fse:fse");
  CHECK(lessons[0]["karkas"]["project"] == "lib");
  CHECK(lessons[0]["karkas"]["trust"] == "code");
  CHECK(lessons[0]["karkas"]["model"] == g.cfg.models["cheap"].model);
  CHECK(lessons[0]["karkas"]["fold"].get<int>() < 10);

  School again;
  write(again.d / "words.ksl", dictionary);
  for (const auto& lesson : lessons) again.formula(answer_of(lesson));
  (void)again.marked();
  for (const auto* block : {"fse", "read", "app"}) CHECK(again.card_of(block) == g.card_of(block));
  CHECK(read(again.d / "words.ksl") == read(g.d / "words.ksl"));
}

TEST_CASE("lessons: the lines of a formula that lived a while are said as a first answer would say them (ADR 0097)") {
  School g;
  g.all();
  // The first lines are gone, others came with higher numbers; the need names who meets it.
  auto card = g.card_of("read");
  const auto line = line_of(card, "give    read.G1");
  auto other = base::replace_all(line, "read.G1 decodes(frame)", "read.G5 keeps(order)");
  other.erase(other.find(" rely="));
  card = base::replace_all(card, line, base::replace_all(base::replace_all(line, "read.G1", "read.G3"), "rely=A1", "rely=\"A4 | (A4 & G5)\"") + "\n" + other);
  card = base::replace_all(card, "need    read.A1 builds(table)", "need    read.A4 builds(table) by=fse:fse.G1");
  write(g.d / "blocks/read/block.ksl", card);
  (void)g.lessons({.what = "read", .trust = "code"});
  const auto lessons = g.written();
  REQUIRE(lessons.size() == 1);
  const auto answer = answer_of(lessons[0]);
  REQUIRE(answer["gives"].size() == 2);
  CHECK(answer["gives"][0]["claim"] == "decodes(frame)");
  CHECK(answer["gives"][0]["rely"] == "A1 | (A1 & G2)");
  CHECK_FALSE(answer["gives"][0].contains("id"));
  CHECK(answer["needs"] == json::parse(R"js([{"claim": "builds(table)"}])js"));
  // The one before it stands in the question with what it says today.
  CHECK(contains(lessons[0]["messages"][1]["content"].get<std::string>(), "G1 builds(table)"));
}

TEST_CASE("lessons: a person may keep the dictionary in another order than the program does (ADR 0097)") {
  School g;
  write(g.d / "words.ksl", words_ksl("type whole_thing\ntype table is=whole_thing\ntype frame\n"));
  g.all();
  const auto text = g.lessons({.what = "fse", .trust = "code"});
  INFO(text);
  const auto lessons = g.written();
  REQUIRE(lessons.size() == 1);
  const auto words = answer_of(lessons[0]).at("words");
  REQUIRE(words.size() == 2);
  CHECK(words[0]["name"] == "whole_thing");
  CHECK(words[1]["name"] == "table");
}

TEST_CASE("lessons: a word comes with the first formula that uses it, an area with the one part of its block (ADR 0097)") {
  School g;
  write(g.d / "words.ksl", words_ksl("type order\ntype frame of=order\ntype table is=order\ntype odd is=table\ntype colour\narea layout\narea spare\n"));
  g.all();
  write(g.d / "blocks/fse/block.ksl", base::replace_all(g.card_of("fse"), "part    fse", "area    defines=layout\npart    fse"));
  (void)g.lessons();
  const auto lessons = g.written();
  REQUIRE(lessons.size() == 3);
  auto names = [&](std::size_t i) {
    std::vector<std::string> out;
    const auto answer = answer_of(lessons[i]);
    for (const auto& w : answer.value("words", json::array())) out.push_back(w["name"]);
    return out;
  };
  CHECK(names(0) == std::vector<std::string>{"order", "table", "layout"});  // the wider word with the one that needs it
  CHECK(names(1) == std::vector<std::string>{"frame"});
  CHECK(names(2).empty());
  CHECK(answer_of(lessons[0])["defines"] == json{"layout"});
  const auto first = lessons[0]["messages"][1]["content"].get<std::string>(), second = lessons[1]["messages"][1]["content"].get<std::string>();
  CHECK(contains(first, "other types: colour\n"));  // no word of a formula to come, and none that is a kind of one
  CHECK(contains(first, "spare"));
  CHECK_FALSE(contains(first, "layout"));
  CHECK(contains(second, "odd"));
}

TEST_CASE("lessons: what is left out is said with the reason, and without a lesson no file is written (ADR 0097)") {
  School g;
  g.table();
  g.frame();
  (void)g.marked({.parts = 2});
  auto text = g.lessons({});
  INFO(text);
  CHECK(contains(text, "no lesson"));
  CHECK(contains(text, "1 without a formula: app:app"));
  CHECK(contains(text, "2 whose guarantees neither tests nor a human vouch for (--trust code takes them): fse:fse, read:read"));
  CHECK(g.written().empty());

  write(g.d / "blocks/fse/block.ksl", base::replace_all(g.card_of("fse"), "ev=build_table", "src=human ev=build_table"));
  text = g.lessons({});
  INFO(text);
  REQUIRE(g.written().size() == 1);
  CHECK(g.written()[0]["karkas"]["trust"] == "human");
  CHECK(contains(text, "1 lesson in"));

  // The same claim twice: the writer of the cards makes one line of it, so no answer gives this card.
  const auto card = g.card_of("fse"), line = line_of(card, "give    fse.G1");
  write(g.d / "blocks/fse/block.ksl", base::replace_all(card, line, line + "\n" + base::replace_all(line, "fse.G1", "fse.G2")));
  CHECK(contains(g.lessons({}), "1 an answer cannot give (it would be written otherwise): fse:fse"));
  write(g.d / "blocks/fse/block.ksl", card);

  // One that stands on a document says what no code shows.
  write(g.d / "blocks/fse/block.ksl", base::replace_all(g.card_of("fse"), line_of(g.card_of("fse"), "give    fse.G1"), "give    fse.G1 builds(table) src=requirement ev=docs/format.md"));
  CHECK(contains(g.lessons({}), "1 that stand on a document: fse:fse"));
  g.main_part();
  (void)g.marked({.what = "app"});
  const auto code = read(g.d / "blocks/read/impl/read.cpp");
  write(g.d / "blocks/read/impl/read.cpp", base::replace_all(code, "return secret_of_read;", "return secret_of_read + 1;"));
  CHECK(contains(g.lessons(), "1 whose code changed since (karkas spec mark --behind): read:read"));
  write(g.d / "blocks/read/impl/read.cpp", code);
  g.cfg.spec.slice_tokens = 20;
  CHECK(contains(g.lessons(), "larger than [spec] slice_tokens"));

  auto odd = g.start().lessons({.file = "x", .trust = "nobody"});
  REQUIRE_FALSE(odd);
  CHECK(contains(odd.error().message, "code, test or human"));
  CHECK_FALSE(g.start().lessons({.file = "x", .what = "nowhere"}).has_value());
}
