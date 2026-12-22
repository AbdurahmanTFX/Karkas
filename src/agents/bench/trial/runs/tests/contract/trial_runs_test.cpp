#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/trial_freeze.hpp"
#include "kk/agents/trial_runs.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/test/git_repo.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::agents;
using base::contains;
namespace fs = std::filesystem;

namespace {

#ifndef _WIN32  // the stand-ins are shell scripts (docs/adr/0046)

// A repository with one correction, a trial over it that is closed, and programs that stand in for Claude Code and Karkas.
struct Trial {
  explicit Trial(std::uint64_t seed = 1) {
    r.set("add.sh", "echo $(($1 - $2))\n");
    const auto first = r.commit("a sum");
    r.set("add.sh", "echo $(($1 + $2))\n");
    r.set("tests/add.sh", "test \"$(sh add.sh 2 3)\" = 5 || { echo wrong sum; exit 1; }\n");
    const auto solved = r.commit("fix the sum");
    plan.name = "toy";
    plan.repository = r.path().string();
    plan.base = first;
    plan.last = solved;
    plan.check = "sh tests/add.sh";
    plan.reps = 2;
    plan.run_usd = 1;
    plan.seed = seed;
    plan.sides = {{.name = "A"}, {.name = "K", .model = "opus", .worker = "haiku"}};
    TrialTask t;
    t.id = "t01";
    t.commit = solved;
    t.kind = "repair";
    t.text = "the sum is wrong";
    t.truth = {"sum"};
    t.tests = {"tests/add.sh"};
    auto t2 = t, t3 = t;
    t2.id = "t02";
    t3.id = "t03";
    t3.only_search = "no check";
    REQUIRE(save_plan(d.path(), plan));
    REQUIRE(save_tasks(d.path(), {t, t2, t3}));
    test::write(d / "PREREG.md", "announced\n");
    test::write(d / "selection.md", "chosen\n");
    test::write(d / "cards/project.ksl", "@project toy\nlang sh\n");
    test::write(d / "cards/block.ksl", "@block sum\npurpose adds\nkind    leaf\n");
    test::write(d / "formulas.json", R"js({"questions": [{"id": "t01", "formula": "repair: computes(sum)"}]})js");
    for (const auto& s : trial_stages()) REQUIRE(freeze(d.path(), s));
    script("karkas", "echo \"$@\" >> " + (d / "karkas.log").string() + "\n");
    claude("");
    o.karkas = d / "karkas";
    o.work = d / "work";
    o.allowed_usd = 100;
    cfg.claude_command = (d / "claude").string();
  }
  void script(const std::string& name, const std::string& text) {
    test::write(d / name, "#!/bin/sh\n" + text);
    fs::permissions(d / name, fs::perms::owner_all);
  }
  // The orchestrator's worker writes the right sum, the agent alone a wrong one. `more`: what K does besides.
  void claude(const std::string& more, const std::string& result = R"("subtype":"success","is_error":false)") {
    script("claude",
           "case \"$*\" in\n"
           "*orchestrator*) echo 'echo $(($2 + $1))' > add.sh\n"
           "  echo '{\"type\":\"assistant\",\"parent_tool_use_id\":null,\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"1\",\"name\":\"Agent\",\"input\":{\"prompt\":\"Block: sum\"}}]}}'\n" +
               more +
               "  ;;\n"
               "*) echo 'echo 6' > add.sh ;;\n"
               "esac\n"
               "echo '{\"type\":\"result\"," + result + R"(,"total_cost_usd":0.5,"num_turns":4,"modelUsage":{"m":{"costUSD":0.5,"inputTokens":1000,"outputTokens":100,"cacheReadInputTokens":8900}}}')" + "\n");
  }
  TrialOutcome run() {
    const auto x = run_trial(d.path(), o, cfg);
    REQUIRE_MESSAGE(x, (x ? "" : x.error().message));
    return *x;
  }
  TrialBill bill() {
    const auto b = bill_of(d.path(), o);
    REQUIRE_MESSAGE(b, (b ? "" : b.error().message));
    return *b;
  }
  test::GitRepo r{"trialrepo"};
  test::TempDir d{"trialruns"};
  TrialPlan plan;
  TrialOptions o;
  project::Config cfg;
};

std::string order(const TrialOutcome& x) {
  std::vector<std::string> names;
  for (const auto& r : x.runs) names.push_back(r.name());
  return base::join(names, " ");
}

#endif

}  // namespace

#ifndef _WIN32
TEST_CASE("trial: every task by every side, judged by the hidden check, and only once") {
  Trial t;
  const auto x = t.run();
  CHECK(x.runs.size() == 8);  // two tasks, two sides, twice; the third task has no check
  CHECK(x.left == 0);
  CHECK(x.stopped.empty());
  CHECK(x.usd == doctest::Approx(4));
  for (const auto& r : x.runs) {
    CAPTURE(r.name());
    CHECK(r.invalid.empty());
    CHECK(r.passed == (r.side == "K"));
    CHECK(r.all_tokens() == 10'000);
    CHECK(r.changed == std::vector<std::string>{"add.sh"});
    CHECK(r.dispatched == (r.side == "K" ? 1 : 0));
    CHECK(contains(r.check_tail, "wrong sum") == (r.side == "A"));
  }
  CHECK(fs::exists(t.d / "runs/t01-K-2.jsonl"));
  CHECK(contains(test::read(t.d / "runs/t01-K-2.patch"), "+echo $(($2 + $1))"));
  CHECK(contains(test::read(t.d / "karkas.log"), "index --project"));  // the side with cards has an index
  CHECK(fs::is_empty(t.d / "work"));
  const auto all = load_runs(t.d.path());
  REQUIRE(all);
  REQUIRE(all->size() == 8);
  CHECK((*all)[0].name() == "t01-A-1");
  CHECK((*all)[0].tokens.at("m").cache_read == 8900);
  CHECK(t.run().runs.empty());
}

TEST_CASE("trial: nothing starts that could go above the allowed sum") {
  Trial t;
  t.o.allowed_usd = 0;
  auto x = t.run();
  CHECK(x.runs.empty());
  CHECK(x.left == 8);
  CHECK(contains(x.stopped, "$0.00 of the allowed $0.00 are spent, another run may cost $1.00"));
  t.o.allowed_usd = 2;
  x = t.run();
  CHECK(x.runs.size() == 3);  // each took $0.50 of the $1.00 it might have
  CHECK(x.left == 5);
}

TEST_CASE("trial: the bill says the most, and after a rehearsal what is likely") {
  Trial t;
  auto b = t.bill();
  CHECK(b.runs == 8);
  CHECK(b.most_usd == doctest::Approx(8));
  CHECK(b.unmeasured == 8);
  CHECK(contains(to_text(b), "only a rehearsal says what they cost"));
  t.o.rehearsal = true;
  CHECK(t.bill().runs == 4);  // two tasks, once by each side
  CHECK(t.run().runs.size() == 4);
  CHECK_FALSE(fs::exists(t.d / "runs"));
  t.o.rehearsal = false;
  b = t.bill();
  CHECK(b.runs == 8);  // a rehearsal does not count
  CHECK(b.unmeasured == 0);
  CHECK(b.likely_usd == doctest::Approx(4));
  CHECK(contains(to_text(b), "likely about $4.00 and 0.1M tokens"));
}

TEST_CASE("trial: the service failing says nothing of a side: all stops, the run is done again") {
  Trial t;
  t.claude("", R"("subtype":"success","is_error":true,"result":"usage limit reached")");
  auto x = t.run();
  CHECK(x.runs.size() == 1);
  CHECK(contains(x.stopped, "usage limit reached"));
  CHECK(x.left == 8);
  CHECK(load_runs(t.d.path())->empty());
  CHECK(load_runs(t.d.path(), false, true)->size() == 1);
  t.claude("");
  CHECK(t.run().runs.size() == 8);
}

TEST_CASE("trial: a run whose orchestrator read code does not count") {
  Trial t;
  t.claude("  echo '{\"type\":\"assistant\",\"parent_tool_use_id\":null,\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"2\",\"name\":\"Bash\",\"input\":{\"command\":\"cat add.sh\"}}]}}'\n");
  t.o.sides = {"K"};
  t.o.tasks = {"t01"};
  t.o.reps = 1;
  const auto x = t.run();
  REQUIRE(x.runs.size() == 1);
  CHECK(contains(x.runs[0].invalid, "the orchestrator read code: Bash cat add.sh"));
  CHECK(x.left == 1);
  CHECK(fs::exists(t.d / "runs/t01-K-1.invalid-1.json"));
  CHECK_FALSE(fs::exists(t.d / "runs/t01-K-1.json"));
}

TEST_CASE("trial: a run in which a side started the program of another one does not count") {
  Trial t;
  t.script("claude",
           "echo 'echo $(($2 + $1))' > add.sh\n"
           "echo '{\"type\":\"assistant\",\"parent_tool_use_id\":null,\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"1\",\"name\":\"Bash\",\"input\":{\"command\":\"cd . && karkas spec "
           "search sum\"}}]}}'\n"
           "echo '{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,\"total_cost_usd\":0.5}'\n");
  t.o.tasks = {"t01"};
  t.o.reps = 1;
  t.o.sides = {"A"};
  auto x = t.run();
  REQUIRE(x.runs.size() == 1);
  CHECK(x.runs[0].invalid == "it started what belongs to another side: karkas");
  CHECK(x.left == 1);
  t.o.sides = {"K"};
  x = t.run();
  REQUIRE(x.runs.size() == 1);
  CHECK_FALSE(contains(x.runs[0].invalid, "another side"));  // its cards are Karkas's own
}

TEST_CASE("trial: a file among the runs that is none is named") {
  test::TempDir d{"trialruns"};
  for (const char* text : {R"({"schema": 1})", R"({"schema": "karkas.trial.run/1", "task": "t01"})", "[]"}) {
    CAPTURE(text);
    test::write(d / "runs/t01-A-1.json", text);
    const auto r = load_runs(d.path());
    REQUIRE_FALSE(r);
    CHECK(contains(r.error().message, "t01-A-1.json is no run of a trial"));
  }
}

TEST_CASE("trial: nothing runs when something changed after it was announced") {
  Trial t;
  test::write(t.d / "cards/block.ksl", "@block sum\npurpose adds two numbers\nkind    leaf\n");
  const auto x = run_trial(t.d.path(), t.o, t.cfg);
  REQUIRE_FALSE(x);
  CHECK(contains(x.error().message, "cards/block.ksl: changed"));
}

TEST_CASE("trial: the seed decides the order") {
  std::set<std::string> orders;
  for (const std::uint64_t seed : {1, 1, 2, 3}) {
    Trial t(seed);
    t.o.reps = 1;
    orders.insert(order(t.run()));
  }
  CHECK(orders.size() >= 2);
  CHECK(orders.size() <= 3);
}
#endif
