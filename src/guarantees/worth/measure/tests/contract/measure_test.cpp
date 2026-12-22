// How well the search finds the place of a change (docs/adr/0095): the numbers on tables worked out by hand.
#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/measure.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;
using base::contains;

namespace {

std::string line_of(const std::string& text, const std::string& head) {
  for (const auto& l : base::split(text, '\n')) {
    if (l.starts_with(head)) return l;
  }
  return {};
}

Subject subject(const std::string& id, const std::vector<std::string>& gives, bool inner = false) {
  Subject s;
  s.id = id;
  s.block = id.substr(0, id.find(':'));
  s.state = "carded";
  int n = 0;
  for (const auto& g : gives) s.gives.push_back({"G" + std::to_string(++n), test::claim(g), inner, "code"});
  return s;
}

// builds(table) is given by b:x and by c:y at once, decodes(frame) by a:one, stores(order) by a:two and d:all.
struct Table {
  project::Words words = test::toy_words("type table\ntype frame\ntype order\ntype colour\n");
  std::vector<Subject> subjects = {subject("a:one", {"decodes(frame)"}), subject("a:two", {"stores(order)", "builds(order)"}), subject("b:x", {"builds(table)"}),
                                   subject("c:y", {"builds(table)"}), subject("d:all", {"stores(order)"}, true)};
  std::vector<int> lines = {10, 20, 30, 40, 50};
  std::vector<Question> ask(const char* json) const {
    auto q = questions_from_json(nlohmann::json::parse(json));
    REQUIRE_MESSAGE(q, (q ? "" : q.error().str()));
    return *q;
  }
  Navigation go(const char* json, const std::string& variant = "v1.1") const {
    const auto v = variant_of(variant);
    REQUIRE_MESSAGE(v, (v ? "" : v.error().str()));
    return navigate(words, subjects, lines, ask(json), *v);
  }
};

}  // namespace

TEST_CASE("measure: places, hits and sizes of one question") {
  const Table t;
  const auto n = t.go(R"js([
    {"id": "one", "formula": "change: decodes(frame)", "truth": ["a"]},
    {"id": "tie", "formula": "repair: builds(table)", "truth": ["c", "d"]},
    {"id": "parts", "formula": "add: stores(order)", "truth": ["d:all"]},
    {"id": "miss", "formula": "add: displays(colour, colour)", "truth": ["b"]}
  ])js");
  REQUIRE(n.answers.size() == 4);
  const auto& one = n.answers[0];
  CHECK(one.low == 1);
  CHECK(one.high == 1);
  CHECK(one.alone);
  CHECK(one.recall == doctest::Approx(1));
  CHECK(one.precision == doctest::Approx(1));
  CHECK(one.found == 1);
  CHECK(one.lines == 10);     // of the parts that were found, though the truth names the block
  CHECK(one.home);
  CHECK(one.tokens > 0);
  const auto& tie = n.answers[1];
  CHECK(tie.low == 1);
  CHECK(tie.high == 2);
  CHECK_FALSE(tie.alone);
  CHECK(tie.recall == doctest::Approx(0.5));
  CHECK(tie.precision == doctest::Approx(0.5));
  const auto& parts = n.answers[2];
  CHECK(parts.high == 2);     // a:two is another part
  CHECK(parts.precision == doctest::Approx(0.5));
  const auto& miss = n.answers[3];
  CHECK(miss.high == 0);
  CHECK(miss.found == 0);
  CHECK(miss.recall == doctest::Approx(0));
  CHECK_FALSE(miss.home);

  CHECK(n.hit_any.hit == 3);
  CHECK(n.hit_any.of == 4);
  CHECK(n.hit_at(1).hit == 1);
  CHECK(n.hit_at(2).hit == 3);
  CHECK(n.hit_at(1, true).hit == 3);  // the kind reading of a tie
  CHECK(n.alone.hit == 1);
  CHECK(n.mrr == doctest::Approx((1.0 + 0.5 + 0.5 + 0) / 4));
  const auto text = to_text(n);
  INFO(text);
  CHECK(contains(text, "miss"));
  CHECK(contains(text, "Hit@3"));
  CHECK(contains(text, "3 of 4"));
  CHECK(contains(text, "add 1 of 2, change 1 of 1, repair 1 of 1"));  // the first three places, by the kind of the task
  CHECK(contains(line_of(text, "a home in the truth"), "3 of 4"));
  CHECK(contains(text, "median: 1 found, 10 lines of code"));  // of 1, 2, 2, 0 and of 10, 70, 70, 0: the lower one of the two in the middle
  const auto j = to_json(n);
  REQUIRE(j["answers"].size() == 4);
  CHECK(j["answers"][1]["id"] == "tie");
  CHECK(j["answers"][1]["high"] == 2);
  CHECK(j["hit_at"]["1"]["strict"]["hit"] == 1);
  CHECK(j["hit_at"]["1"]["kind"]["hit"] == 3);
}

TEST_CASE("measure: the first place of a block counts, its other parts do not push others down") {
  const Table t;
  // a:two gives both, d:all one: the places of blocks are a, then d.
  const auto n = t.go(R"js([{"id": "x", "formula": "add: stores(order); builds(order)", "truth": ["d"]}])js");
  REQUIRE(n.answers.size() == 1);
  CHECK(n.answers[0].high == 2);
}

TEST_CASE("measure: the interval of a share and the comparison of two profiles") {
  const auto s = wilson(8, 10);
  CHECK(s.low == doctest::Approx(0.490).epsilon(0.01));
  CHECK(s.high == doctest::Approx(0.943).epsilon(0.01));
  CHECK(wilson(0, 0).high == doctest::Approx(1));
  CHECK(wilson(0, 5).low == doctest::Approx(0));
  CHECK(same_chance(0, 0) == doctest::Approx(1));
  CHECK(same_chance(5, 0) == doctest::Approx(0.0625));
  CHECK(same_chance(3, 1) == doctest::Approx(0.625));
}

TEST_CASE("measure: a profile with parts of it switched off or on") {
  const auto v = variant_of("v1.1-rules-closure");
  REQUIRE(v);
  CHECK(v->profile.name == "v1.1-rules-closure");
  CHECK_FALSE(v->profile.rules);
  CHECK_FALSE(v->profile.closure);
  CHECK(v->profile.roles);
  CHECK(v->impl);
  const auto one = variant_of("legacy+roles");
  REQUIRE(one);
  CHECK(one->profile.roles);
  CHECK_FALSE(one->profile.kinship);
  const auto wrong = variant_of("v1.1-colour");
  REQUIRE_FALSE(wrong);
  CHECK(contains(wrong.error().message, "roles"));  // the words there are
  CHECK_FALSE(variant_of("v7"));

  const Table t;
  const char* q = R"js([{"id": "x", "formula": "add: stores(order)", "truth": ["d"]}])js";
  CHECK(t.go(q).answers[0].high == 2);
  CHECK(t.go(q, "v1.1-impl").answers[0].high == 0);  // how d does it is not looked at
}

TEST_CASE("measure: two profiles side by side") {
  const Table t;
  const char* q = R"js([{"id": "x", "formula": "add: stores(order)", "truth": ["d"]}, {"id": "y", "formula": "change: decodes(frame)", "truth": ["a"]}])js";
  const auto text = compared(t.go(q), t.go(q, "v1.1-impl"));
  INFO(text);
  CHECK(contains(text, "only v1.1 1, only v1.1-impl 0, both 1, neither 0"));
  CHECK(contains(text, "1.00"));
  CHECK(contains(text, "  only v1.1: x\n"));  // the question that made the difference
  CHECK_FALSE(contains(text, "  only v1.1-impl:"));
  CHECK(contains(compared(t.go(q, "v1.1-impl"), t.go(q)), "  only v1.1: x\n"));
}

TEST_CASE("measure: questions are read whole or not at all") {
  CHECK_FALSE(questions_from_json(nlohmann::json::parse(R"js({"id": "x"})js")));
  CHECK_FALSE(questions_from_json(nlohmann::json::parse(R"js([{"id": "x", "formula": "add: decodes(", "truth": ["a"]}])js")));
  CHECK_FALSE(questions_from_json(nlohmann::json::parse(R"js([{"id": "x", "formula": "add: decodes(frame)"}])js")));
  const auto q = questions_from_json(nlohmann::json::parse(R"js({"questions": [{"id": "x", "text": "a frame", "truth": ["a"]}, {"id": "y", "formula": {"kind": "repair", "need": ["decodes(frame)"]}, "truth": ["b"]}]})js"));
  REQUIRE(q);
  CHECK_FALSE((*q)[0].asked);  // nobody has said it in claims yet
  CHECK((*q)[1].asked);
  CHECK((*q)[1].task.kind == "repair");
  // Written and read again they say the same.
  const auto again = questions_from_json(questions_to_json(*q));
  REQUIRE(again);
  CHECK(questions_to_json(*again) == questions_to_json(*q));
}

TEST_CASE("measure: a truth the project does not know is named") {
  const Table t;
  const auto n = t.go(R"js([{"id": "x", "formula": "change: decodes(frame)", "truth": ["a", "gone"]}])js");
  CHECK(n.answers[0].high == 1);
  CHECK(n.answers[0].recall == doctest::Approx(0.5));
  CHECK(contains(n.answers[0].problem, "gone"));
}

TEST_CASE("measure: a question nobody has said in claims, or whose words are unknown, is a miss that is named") {
  const Table t;
  const auto n = t.go(R"js([{"id": "x", "text": "a frame", "truth": ["a"]}, {"id": "y", "formula": "add: decodes(nothing)", "truth": ["a"]}])js");
  CHECK(n.hit_any.of == 2);
  CHECK(n.hit_any.hit == 0);
  CHECK(contains(n.answers[0].problem, "no formula"));
  CHECK(contains(n.answers[1].problem, "'nothing'"));
}
