// How well the search finds the place of a change (docs/adr/0095): the numbers on tables worked out by hand.
#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>
#include <utility>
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

namespace {

// So many questions: found by both, only by the first, only by the second, by neither.
struct Pair {
  Navigation first, second;
  Pair(int both, int only_first, int only_second, int neither) {
    first.profile = second.profile = "v1.1";
    auto add = [&](int n, bool a, bool b) {
      for (; n > 0; --n) {
        const auto id = "q" + std::to_string(first.answers.size());
        for (auto [into, found] : {std::pair(&first, a), std::pair(&second, b)}) {
          auto& x = into->answers.emplace_back();
          x.id = id;
          x.low = x.high = found ? 3 : 4;
        }
      }
    };
    add(both, true, true);
    add(only_first, true, false);
    add(only_second, false, true);
    add(neither, false, false);
    first.bill = Bill{100, 800'000, 20'000, 2.0, {"big"}};
    second.bill = Bill{100, 790'000, 21'000, 0.1, {"small"}};
  }
  Verdict verdict(const AcceptOptions& o = {}) const {
    const auto v = accept(first, second, o);
    REQUIRE_MESSAGE(v, (v ? "" : v.error().str()));
    return *v;
  }
};

}  // namespace

TEST_CASE("measure: the difference of two shares over the same questions with its interval (ADR 0097)") {
  // Newcombe, Improved confidence intervals for the difference between binomial proportions based on paired data (1998), method 10.
  auto d = paired(36, 12, 2, 0);
  CHECK(d.value == doctest::Approx(-0.2));
  CHECK(d.low == doctest::Approx(-0.3404).epsilon(0.001));
  CHECK(d.high == doctest::Approx(-0.0569).epsilon(0.001));
  d = paired(36, 14, 0, 0);
  CHECK(d.low == doctest::Approx(-0.4167).epsilon(0.001));
  CHECK(d.high == doctest::Approx(-0.1528).epsilon(0.001));
  // Where the two agree a little more than by chance the correction leaves nothing of it (method MOVER-NW of the R package ratesci on this table).
  d = paired(1, 1, 7, 12);
  CHECK(d.low == doctest::Approx(0.0256).epsilon(0.002));
  CHECK(d.high == doctest::Approx(0.5069).epsilon(0.001));
  // Turned round it says the same with the other sign.
  const auto back = paired(36, 2, 12, 0);
  CHECK(back.low == doctest::Approx(0.0569).epsilon(0.001));
  CHECK(back.high == doctest::Approx(0.3404).epsilon(0.001));
  CHECK(paired(0, 0, 0, 0).low == doctest::Approx(-1));  // nothing was asked: anything may be
  CHECK(paired(0, 0, 0, 0).high == doctest::Approx(1));
}

TEST_CASE("measure: a cheaper model is taken when it finds as much and that is shown (ADR 0097)") {
  const auto good = Pair(480, 20, 22, 78).verdict();
  INFO(good.text);
  CHECK(good.accepted);
  CHECK(contains(good.text, "first   500 of 600"));
  CHECK(contains(good.text, "second  502 of 600"));
  CHECK(contains(good.text, "both 480, only the first 20, only the second 22, neither 78"));
  CHECK(contains(good.text, "20.0 times cheaper"));
  CHECK(contains(good.text, "$0.0200"));  // of a part
  CHECK(contains(good.text, "big"));
  CHECK(contains(good.text, "small"));
  CHECK(good.text.ends_with("accepted\n"));

  // As good as it looks, but so few questions show nothing.
  const auto few = Pair(32, 2, 2, 4).verdict();
  INFO(few.text);
  CHECK_FALSE(few.accepted);
  CHECK(contains(few.text, "not shown"));
  CHECK(contains(few.text, "questions would show it"));
  CHECK(few.text.ends_with("not accepted\n"));
  CHECK(Pair(32, 2, 2, 4).verdict({.points = 30}).accepted);
  const auto less = Pair(34, 2, 1, 3).verdict().text;  // a little less than the other one, no more than is allowed
  CHECK(contains(less, "2.5 points less"));
  CHECK(contains(less, "questions would show it"));

  // Worse than is allowed, and more questions would hardly change it.
  const auto worse = Pair(400, 90, 10, 100).verdict();
  INFO(worse.text);
  CHECK_FALSE(worse.accepted);
  CHECK(contains(worse.text, "13.3 points less"));
  CHECK_FALSE(contains(worse.text, "questions would show it"));

  // As many times cheaper as is asked, no less.
  CHECK_FALSE(Pair(480, 20, 22, 78).verdict({.times = 25}).accepted);
  Pair even(480, 20, 22, 78);
  even.first.bill->usd = 4;
  even.second.bill->usd = 1;
  CHECK(even.verdict({.times = 4}).accepted);
}

TEST_CASE("measure: what a formula cost is compared by the part, and only when it is known (ADR 0097)") {
  Pair p(480, 20, 22, 78);
  p.second.bill->parts = 50;  // the same money for half of the parts
  CHECK(contains(p.verdict().text, "10.0 times cheaper"));
  p.second.bill->usd = 0;  // a machine of one's own
  auto v = p.verdict();
  INFO(v.text);
  CHECK(v.accepted);
  CHECK(contains(v.text, "16220 tokens with small: no price is known for small: it counts as free"));  // and no $0
  p.first.bill->usd = 0;
  v = p.verdict();
  INFO(v.text);
  CHECK_FALSE(v.accepted);
  CHECK(contains(v.text, "no price is known for big"));
  CHECK(contains(v.text, "[prices]"));
  p.first.bill->input = p.first.bill->output = 0;
  CHECK(contains(p.verdict().text, "no run is known that wrote the formulas of the first"));
  CHECK_FALSE(p.verdict().accepted);
  p.first.bill.reset();
  CHECK_FALSE(p.verdict().accepted);
}

TEST_CASE("measure: only answers to the same questions are compared (ADR 0097)") {
  const Pair p(3, 1, 0, 0);
  auto other = p.second;
  other.answers.pop_back();
  auto v = accept(p.first, other, {});
  REQUIRE_FALSE(v);
  CHECK(contains(v.error().message, "q3"));
  CHECK_FALSE(accept(other, p.first, {}).has_value());
  CHECK_FALSE(accept(Navigation{}, Navigation{}, {}).has_value());
  v = accept(p.first, Navigation{}, {});
  REQUIRE_FALSE(v);
  CHECK(contains(v.error().message, "no question"));
}

TEST_CASE("measure: a measurement is read from the file it was written to (ADR 0097)") {
  const Table t;
  auto n = t.go(R"js([{"id": "x", "formula": "add: stores(order)", "truth": ["d"]}, {"id": "y", "formula": "change: decodes(nothing)", "truth": ["a"]}])js");
  n.bill = Bill{4, 1000, 200, 0.5, {"m"}};
  const auto again = navigation_from_json(to_json(n));
  REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
  CHECK(to_json(*again) == to_json(n));
  CHECK(to_text(*again) == to_text(n));
  const auto two = navigation_from_json(nlohmann::json::array({to_json(n), to_json(n)}));
  REQUIRE_FALSE(two);
  CHECK(contains(two.error().message, "two profiles"));
  CHECK_FALSE(navigation_from_json(nlohmann::json{{"schema", "karkas.spec.search/1"}}).has_value());
  CHECK_FALSE(navigation_from_json(nlohmann::json{{"schema", "karkas.spec.navigation/1"}, {"answers", {{{"low", 1}}}}}).has_value());
  n.bill.reset();
  CHECK_FALSE(to_json(n).contains("bill"));
}
