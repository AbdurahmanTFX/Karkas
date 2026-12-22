#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::agents;

namespace {

TrialPlan plan(const test::TempDir& d) {
  TrialPlan p;
  p.name = "lz";
  p.repository = d.path().string();
  p.base = "v1";
  p.last = "v2";
  p.check = "make test";
  p.sides = {{.name = "A"}, {.name = "K", .model = "opus", .worker = "haiku"}, {.name = "G", .mcp = "g.json", .prepare = "g index ."}};
  return p;
}

}  // namespace

TEST_CASE("trial: the plan is read as it was written") {
  test::TempDir d{"trialplan"};
  auto p = plan(d);
  p.seed = 18'446'744'073'709'551'000ULL;
  p.gate.cost = 0.5;
  p.profiles = {"legacy"};
  REQUIRE(save_plan(d.path(), p));
  const auto r = load_plan(d.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->seed == p.seed);
  CHECK(r->gate.cost == doctest::Approx(0.5));
  CHECK(r->gate.hit_any == doctest::Approx(0.7));
  CHECK(r->profiles == p.profiles);
  REQUIRE(r->sides.size() == 3);
  CHECK(r->side("K")->worker == "haiku");
  CHECK(r->side("G")->prepare == "g index .");
  CHECK(r->side("K1") == nullptr);
  CHECK(r->side("K")->has_cards());
  CHECK_FALSE(r->side("G")->has_cards());
  CHECK(wrong_with(*r).empty());
}

TEST_CASE("trial: a file that says nothing of what it is, is no plan") {
  test::TempDir d{"trialplan"};
  for (const char* text : {R"({"schema": 1})", R"({"name": "zstd"})", "[]", "no json"}) {
    CAPTURE(text);
    test::write(d / "trial.json", text);
    const auto r = load_plan(d.path());
    REQUIRE_FALSE(r);
    CHECK(base::contains(r.error().message, "trial.json is no karkas.trial/1"));
  }
}

TEST_CASE("trial: what a run could not start with is said before it") {
  test::TempDir d{"trialplan"};
  auto p = plan(d);
  p.check.clear();
  p.repository = (d / "nowhere").string();
  p.sides = {{.name = "K"}, {.name = "K"}, {.name = "Z"}, {.name = "G"}, {.name = "B", .worker = "haiku"}};
  const auto w = base::join(wrong_with(p), "\n");
  INFO(w);
  CHECK(base::contains(w, "check:"));
  CHECK(base::contains(w, "repository:"));
  CHECK(base::contains(w, "A is what the others are compared with"));
  CHECK(base::contains(w, "K stands there twice"));
  CHECK(base::contains(w, "'Z' is none of"));
  CHECK(base::contains(w, "G needs mcp"));
  CHECK(base::contains(w, "worker is for K"));
}

TEST_CASE("trial: the tasks are read as they were written, a wrong one is refused") {
  test::TempDir d{"trialplan"};
  TrialTask t;
  t.id = "t01";
  t.commit = "abc";
  t.kind = "repair";
  t.text = "it doubles \"every\" frame\n";
  t.truth = {"lib.fse", "lib.read"};
  t.tests = {"tests/a.c"};
  t.known = true;
  REQUIRE(save_tasks(d.path(), {t}));
  auto r = load_tasks(d.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  REQUIRE(r->size() == 1);
  CHECK((*r)[0].text == t.text);
  CHECK((*r)[0].truth == t.truth);
  CHECK((*r)[0].known);
  REQUIRE(save_tasks(d.path(), {t, t}));
  CHECK_FALSE(load_tasks(d.path()));
  t.kind = "fix";
  REQUIRE(save_tasks(d.path(), {t}));
  CHECK_FALSE(load_tasks(d.path()));
  test::write(d / "tasks.json", "[]");
  CHECK_FALSE(load_tasks(d.path()));
  CHECK_FALSE(load_plan(d.path()));  // there is none
}
