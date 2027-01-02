#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/trial_copies.hpp"
#include "kk/base/text.hpp"
#include "kk/test/git_repo.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::agents;
using base::contains;
namespace fs = std::filesystem;

namespace {

// A program of one line and a test that came with its correction.
struct Repo {
  Repo() {
    r.set("add.sh", "echo $(($1 - $2))\n");
    r.set(".gitignore", "*.log\n");
    r.set("tests/old.sh", "exit 0\n");
    first = r.commit("a sum");
    r.set("add.sh", "echo $(($1 + $2))\n");
    r.set("tests/add.sh", "test \"$(sh add.sh 2 3)\" = 5 || { echo wrong sum; exit 1; }\n");
    fs::remove(r.path() / "tests/old.sh");
    solved = r.commit("fix the sum");
    r.set("later.txt", "what came after\n");
    last = r.commit("later");
    plan.repository = r.path().string();
    plan.check = "sh tests/add.sh";
    task.id = "t01";
    task.commit = solved;
    task.kind = "repair";
    task.tests = {"tests/add.sh", "tests/old.sh"};
  }
  TrialCheck check(const std::string& patch) {
    const auto c = hidden_check(plan, d.path(), task, patch, d / "work");
    REQUIRE_MESSAGE(c, (c ? "" : c.error().message));
    return *c;
  }
  std::string wrong() {
    const auto w = wrong_with_check(plan, d.path(), task, d / "work");
    REQUIRE_MESSAGE(w, (w ? "" : w.error().message));
    return *w;
  }
  // What a side leaves that writes `add` into add.sh.
  std::string patch_of(const std::string& add) {
    const auto copy = d / ("side" + std::to_string(++sides));
    REQUIRE(copy_at(r.path(), first, copy));
    REQUIRE(begin_work(copy));
    test::write(copy / "add.sh", add);
    const auto c = change_in(copy);
    REQUIRE_MESSAGE(c, (c ? "" : c.error().message));
    return c->patch;
  }
  test::GitRepo r{"trialrepo"};
  test::TempDir d{"trialcopies"};
  std::string first, solved, last;
  TrialPlan plan;
  TrialTask task;
  int sides = 0;
};

}  // namespace

TEST_CASE("trial: a copy is the repository at a commit and knows nothing of what came later") {
  Repo x;
  const auto copy = x.d / "copy";
  REQUIRE(copy_at(x.r.path(), x.solved, copy));
  CHECK(test::read(copy / "add.sh") == "echo $(($1 + $2))\n");
  CHECK_FALSE(fs::exists(copy / "later.txt"));
  CHECK_FALSE(fs::exists(copy / "tests/old.sh"));
  CHECK_FALSE(fs::exists(copy.string() + ".index"));
  base::RunOptions o;
  o.argv = {"git", "-C", copy.string(), "log", "--all", "--format=%s"};
  const auto log = base::run(o);
  REQUIRE(log);
  CHECK(base::trim(log->output) == "the repository");
  CHECK(x.r.git({"status", "--porcelain"}).empty());  // the repository was only read
  CHECK(x.r.git({"rev-parse", "HEAD"}) == x.last);
  CHECK_FALSE(copy_at(x.r.path(), x.first, copy));  // something is there
  CHECK_FALSE(copy_at(x.r.path(), "nowhere", x.d / "other"));
  CHECK_FALSE(copy_at(x.r.path(), "--all", x.d / "other"));
}

#ifdef _WIN32
const std::string kOdd = "src/новый звук.sh";  // Windows has no name with a quote in it
#else
const std::string kOdd = "src/новый \"звук\".sh";
#endif

TEST_CASE("trial: the change of a side is without the cards, the files of the stand and what the project ignores") {
  Repo x;
  const auto copy = x.d / "copy";
  test::write(x.d / "cards/lib/block.ksl", "@block lib\n");
  test::write(x.d / "cards/karkas.toml", "[models]\n");
  test::write(x.d / "cards/cost.json", "{}");
  REQUIRE(copy_at(x.r.path(), x.first, copy));
  REQUIRE(lay_over(copy, x.d / "cards"));
  CHECK_FALSE(fs::exists(copy / "cost.json"));
  test::write(copy / "GUIDE of it.md", "how to use the cards\n");
  test::write(copy / ".graph/graph.db", "an index of another tool\n");
  REQUIRE(begin_work(copy));
  auto none = change_in(copy);
  REQUIRE(none);
  CHECK(none->patch.empty());
  CHECK(none->changed.empty());
  test::write(copy / "add.sh", "echo $(($1 + $2))\n");
  test::write(copy / "src/new.sh", "echo new\n");
  test::write(copy / kOdd, "echo a name git puts in quotes\n");
  test::write(copy / "run.log", "noise\n");
  test::write(copy / "lib/block.ksl", "@block lib\npurpose changed\n");
  test::write(copy / "lib/new.ksl", "@block new\n");
  test::write(copy / ".karkas/index.db", "x");
  test::write(copy / "GUIDE of it.md", "changed\n");
  test::write(copy / ".graph/graph.db-wal", "what its server writes while the side works\n");
  test::write(copy / "lib/new.sh", "echo a folder of the cards is no index\n");
  fs::remove(copy / "tests/old.sh");
  const auto c = change_in(copy);
  REQUIRE_MESSAGE(c, (c ? "" : c.error().message));
  CHECK(c->changed == std::vector<std::string>{"add.sh", "lib/new.sh", "src/new.sh", kOdd, "tests/old.sh"});
  CHECK(c->added == std::vector<std::string>{"lib/new.sh", "src/new.sh", kOdd});
  CHECK(contains(c->patch, "+echo $(($1 + $2))"));
  CHECK_FALSE(contains(c->patch, "ksl"));
  CHECK_FALSE(contains(c->patch, "GUIDE"));
}

TEST_CASE("trial: the hidden check judges the change with the tests of the commit that solved it") {
  Repo x;
  CHECK_FALSE(x.check("").passed);
  CHECK(contains(x.check("").tail, "wrong sum"));
  CHECK(x.check(x.patch_of("echo $(($2 + $1))\n")).passed);
  CHECK_FALSE(x.check(x.patch_of("echo 6\n")).passed);
  const auto unfit = x.check("--- a/add.sh\n+++ b/add.sh\n@@ -1 +1 @@\n-something else\n+echo 5\n");
  CHECK_FALSE(unfit.passed);
  CHECK(contains(unfit.tail, "does not fit"));
  CHECK(fs::is_empty(x.d / "work"));  // its copies are gone
}

#ifndef _WIN32  // the checks are lines of a Unix shell
TEST_CASE("trial: a check that proves nothing is found before the first run") {
  Repo x;
  CHECK(x.wrong().empty());
  x.plan.check = "true";
  CHECK(contains(x.wrong(), "passes without the change"));
  x.plan.check = "echo broken tool; exit 3";
  CHECK(contains(x.wrong(), "fails with the change (run 1 of 3): broken tool"));
  // Fails every second time.
  x.plan.check = "sh tests/add.sh && if test -e flag; then rm flag; echo not again; exit 1; else touch flag; fi";
  CHECK(contains(x.wrong(), "run 2 of 3"));
  // Fails the third time.
  x.plan.check = "sh tests/add.sh && { echo x >> runs; test $(wc -l < runs) -lt 3; }";
  CHECK(contains(x.wrong(), "run 3 of 3"));
  x.task.tests.clear();
  CHECK(contains(x.wrong(), "changed no test"));
  test::write(x.d / "checks/t01.sh", "test \"$(sh add.sh 1 1)\" = 2\n");
  x.task.check = "checks/t01.sh";
  CHECK(x.wrong().empty());
}
#endif

TEST_CASE("trial: the cards come from the base with what they cost") {
  Repo x;
  CHECK_FALSE(take_cards(x.d.path()));  // nothing was marked
  test::write(x.d / "base/project.ksl", "@project toy\nlang c\n");
  test::write(x.d / "base/karkas.toml", "[models]\n");
  test::write(x.d / "base/lib/block.ksl", "@block lib\npurpose adds\nkind    leaf\n");
  test::write(x.d / "base/lib/lib.c", "int add(int a, int b) { return a + b; }\n");
  test::write(x.d / "base/.karkas/changes/C-0001.ksl", "x");
  test::write(x.d / "base/.karkas/runs/20261201-100000-001-marker-lib.jsonl",
              R"({"type": "run_start", "role": "marker", "block": "lib", "ts": 1}
{"type": "run_end", "role": "marker", "block": "lib", "outcome": "formula", "cost_usd": 0.25, "input_tokens": 1000, "output_tokens": 70, "steps": 1, "ts": 2}
)");
  const auto r = take_cards(x.d.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(fs::exists(x.d / "cards/project.ksl"));
  CHECK(fs::exists(x.d / "cards/karkas.toml"));
  CHECK(fs::exists(x.d / "cards/lib/block.ksl"));
  CHECK_FALSE(fs::exists(x.d / "cards/lib/lib.c"));
  CHECK_FALSE(fs::exists(x.d / "cards/.karkas"));
  const auto cost = nlohmann::json::parse(test::read(x.d / "cards/cost.json"));
  CHECK(cost["runs"] == 1);
  CHECK(cost["usd"] == 0.25);
  CHECK(cost["input"] == 1000);
  CHECK(cost["output"] == 70);
  CHECK(cost["of_role"]["marker"] == 0.25);
  CHECK_FALSE(take_cards(x.d.path()));  // once
}
