#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/trial_asked.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::agents;
using nlohmann::json;

namespace {

analysis::Unit unit(const std::string& name, const std::string& path, const std::string& kind = "function") {
  analysis::Unit u;
  u.block = "lib";
  u.name = name;
  u.kind = kind;
  u.at = {{path, 1, 3}};
  return u;
}

analysis::UnitGraph code() {
  analysis::UnitGraph g;
  g.units = {unit("Ring::advance", "src/ring.cpp"), unit("wrap_index", "src/ring.cpp"), unit("Ring", "src/ring.cpp", "type"), unit("capacity_of", "src/ring.cpp"),
             unit("decode_block", "src/codec.cpp"), unit("encode_block", "src/codec.cpp"), unit("checksum", "src/codec.cpp"), unit("codec", "src/codec.cpp"),
             unit("only_one", "src/small.cpp"), unit("kTable", "src/codec.cpp", "data")};
  return g;
}

}  // namespace

TEST_CASE("trial: a model that names what the files define knows the repository") {
  std::vector<std::string> asked;
  const auto k = knows_code(code(), "toy", 10, 1, [&](const std::string& prompt) -> Result<TrialAnswer> {
    asked.push_back(prompt);
    return TrialAnswer{base::contains(prompt, "ring.cpp") ? "advance()\nwrap_index\nmade_up" : "unknown", 0.25};
  });
  REQUIRE(k);
  REQUIRE(k->files.size() == 2);  // one name says nothing, "Ring" is short, "codec" stands in the path
  CHECK(base::contains(asked[0], "the repository toy"));
  int right = 0;
  for (const auto& f : k->files) {
    CHECK(f.names == 3);
    right += f.right;
  }
  CHECK(right == 2);
  CHECK(k->share() == doctest::Approx(2.0 / 6));
  CHECK(k->usd == doctest::Approx(0.5));
}

TEST_CASE("trial: the files asked about are chosen by the seed, and no more than wanted") {
  auto path = [](std::uint64_t seed) {
    const auto k = knows_code(code(), "toy", 1, seed, [](const std::string&) -> Result<TrialAnswer> { return TrialAnswer{"unknown", 0}; });
    REQUIRE(k);
    REQUIRE(k->files.size() == 1);
    return k->files[0].path;
  };
  CHECK(path(3) == path(3));
  std::set<std::string> seen;
  for (std::uint64_t s = 0; s < 20; ++s) seen.insert(path(s));
  CHECK(seen.size() == 2);
  const auto none = knows_code(code(), "toy", 1, 1, [](const std::string&) -> Result<TrialAnswer> { return fail("x", "no answer"); });
  CHECK_FALSE(none);
}

TEST_CASE("trial: a task is known when the model names a changed function its text does not name") {
  TrialTask t;
  t.text = "decode_block crashes on a block of zero bytes";
  t.functions = {"decode_block", "Codec::read_header", "at"};
  auto says = [&](const std::string& answer) {
    const auto k = knows_task(t, "toy", [&](const std::string&) -> Result<TrialAnswer> { return TrialAnswer{answer, 0}; });
    REQUIRE(k);
    return *k;
  };
  CHECK(says("read_header"));
  CHECK_FALSE(says("decode_block, at"));  // the first stands in the text, the other is a word
  CHECK_FALSE(says("unknown"));
  t.functions = {"decode_block"};
  int asked = 0;
  CHECK(knows_task(t, "toy", [&](const std::string&) -> Result<TrialAnswer> { ++asked; return TrialAnswer{"x", 0}; }) == false);
  CHECK(asked == 0);  // there is nothing to know
}

namespace {

struct Asked {
  Asked() {
    std::vector<TrialTask> tasks;
    for (const auto* id : {"t01", "t02", "t03"}) {
      TrialTask t;
      t.id = id;
      t.kind = tasks.size() == 1 ? "add" : "repair";
      t.text = std::string("text of ") + id;
      t.truth = {"lib"};
      tasks.push_back(t);
    }
    REQUIRE(save_tasks(d.path(), tasks));
  }
  FindTask find() {
    return [this](const FindingOptions& o) -> Result<Found> {
      calls.push_back(o);
      if (o.text == bad) return fail("spec.task", "no word for it");
      Found f;
      f.formula = "repair: computes(" + std::to_string(calls.size()) + ")";
      f.causes = {"lib:sum", "lib:add"};
      f.cost = 0.5;
      f.tokens.input = 100;
      f.tokens.cache_read = 10;
      return f;
    };
  }
  json file(const std::string& name) { return json::parse(test::read(d / name)); }
  test::TempDir d{"trialasked"};
  std::vector<FindingOptions> calls;
  std::string bad = "text of t02";
};

}  // namespace

TEST_CASE("trial: every task is said once in the words of the project, a failure is asked again") {
  Asked a;
  auto r = say_tasks(a.d.path(), a.find(), 10);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->asked == 3);
  CHECK(r->usd == doctest::Approx(1));
  CHECK(r->failed == std::vector<std::string>{"t02: no word for it"});
  for (const auto& o : a.calls) {
    CHECK_FALSE(o.mark);  // nothing of the base may change
    CHECK(o.localize == false);
    CHECK(o.formula.empty());
  }
  CHECK(a.calls[0].bug);
  CHECK_FALSE(a.calls[1].bug);
  auto j = a.file("formulas.json");
  CHECK(j["questions"][0]["formula"] == "repair: computes(1)");
  CHECK(j["questions"][0]["truth"] == json::array({"lib"}));
  CHECK_FALSE(j["questions"][1].contains("formula"));
  CHECK(j["usd"] == doctest::Approx(1));
  CHECK(j["tokens"] == 220);
  a.bad.clear();
  r = say_tasks(a.d.path(), a.find(), 10);
  REQUIRE(r);
  CHECK(r->asked == 1);
  j = a.file("formulas.json");
  REQUIRE(j["questions"].size() == 3);
  CHECK(j["questions"][1]["id"] == "t02");
  CHECK(j["questions"][1]["formula"] == "repair: computes(4)");
  CHECK(j["usd"] == doctest::Approx(1.5));
}

TEST_CASE("trial: a sum a person wrote as words is counted anew") {
  Asked a;
  a.bad.clear();
  test::write(a.d / "formulas.json", R"({"usd": "nothing", "tokens": null, "questions": []})");
  const auto r = say_tasks(a.d.path(), a.find(), 10);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(a.file("formulas.json")["usd"] == doctest::Approx(1.5));
  CHECK(a.file("formulas.json")["tokens"] == 330);
}

TEST_CASE("trial: no task is asked about once the sum is spent") {
  Asked a;
  a.bad.clear();
  const auto r = say_tasks(a.d.path(), a.find(), 0.6);
  REQUIRE(r);
  CHECK(r->asked == 2);
  CHECK(base::contains(r->stopped, "1 tasks are left"));
  const auto none = say_tasks(a.d.path(), a.find(), 0);
  REQUIRE(none);
  CHECK(none->asked == 0);
}

TEST_CASE("trial: a model reads the first places of the bugs only") {
  Asked a;
  CHECK_FALSE(name_causes(a.d.path(), a.find(), 10));  // the formulas come first
  a.bad.clear();                                       // t02 has a formula too, but it is no bug
  REQUIRE(say_tasks(a.d.path(), a.find(), 10));
  a.calls.clear();
  const auto r = name_causes(a.d.path(), a.find(), 10);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->asked == 2);
  REQUIRE(a.calls.size() == 2);
  CHECK(a.calls[0].formula == "repair: computes(1)");
  CHECK(a.calls[0].localize == true);
  CHECK_FALSE(a.calls[0].mark);
  CHECK(a.file("causes.json")["causes"][1] == json({{"id", "t03"}, {"parts", {"lib:sum", "lib:add"}}}));
}

TEST_CASE("trial: an answer that was paid is written before the next question, one on a file too (ADR 0099)") {
  Asked a;
  TrialPlan plan;
  plan.name = "toy";
  REQUIRE(save_plan(a.d.path(), plan));
  auto tasks = *load_tasks(a.d.path());
  for (auto& t : tasks) t.functions = {"advance_" + t.id};
  REQUIRE(save_tasks(a.d.path(), tasks));
  std::vector<std::string> prompts;
  std::size_t fails = 2;
  const AskModel ask = [&](const std::string& prompt) -> Result<TrialAnswer> {
    prompts.push_back(prompt);
    if (prompts.size() == fails) return fail("net", "no answer");
    return TrialAnswer{"unknown", 0.1};
  };
  CHECK_FALSE(ask_known(a.d.path(), code(), ask, 1));  // the second file
  CHECK(a.file("known.json")["usd"] == doctest::Approx(0.1));
  fails = 4;
  CHECK_FALSE(ask_known(a.d.path(), code(), ask, 1));  // the first task
  CHECK(prompts[2] == prompts[1]);
  CHECK(a.file("known.json")["files"].size() == 2);
  const auto r = ask_known(a.d.path(), code(), ask, 1);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->usd == doctest::Approx(0.3));
  CHECK(prompts.size() == 7);  // one file, the other twice, the first task twice, two more
  CHECK(prompts[4] == prompts[3]);
  const auto j = a.file("known.json");
  CHECK(j["usd"] == doctest::Approx(0.5));
  CHECK(j["tasks"].size() == 3);
  CHECK_FALSE(j.contains("said"));  // only as long as files are asked about
}

TEST_CASE("trial: no file is asked about once the sum is spent (ADR 0099)") {
  Asked a;
  TrialPlan plan;
  plan.name = "toy";
  REQUIRE(save_plan(a.d.path(), plan));
  auto tasks = *load_tasks(a.d.path());
  for (auto& t : tasks) t.functions = {"advance_" + t.id};
  REQUIRE(save_tasks(a.d.path(), tasks));
  int asked = 0;
  const AskModel ask = [&](const std::string&) -> Result<TrialAnswer> {
    ++asked;
    return TrialAnswer{"unknown", 0.1};
  };
  auto r = ask_known(a.d.path(), code(), ask, 0.05);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(asked == 1);
  CHECK(r->asked == 0);
  CHECK(r->usd == doctest::Approx(0.1));
  CHECK(base::contains(r->stopped, "$0.1000 of the allowed $0.05 are spent"));
  r = ask_known(a.d.path(), code(), ask, 1);
  REQUIRE(r);
  CHECK(asked == 5);
  CHECK(r->asked == 3);
}

TEST_CASE("trial: what the model knows is asked before the tasks are closed, each thing once") {
  Asked a;
  TrialPlan plan;
  plan.name = "toy";
  REQUIRE(save_plan(a.d.path(), plan));
  auto tasks = *load_tasks(a.d.path());
  for (auto& t : tasks) t.functions = {"advance_" + t.id};
  REQUIRE(save_tasks(a.d.path(), tasks));
  std::vector<std::string> prompts;
  const AskModel ask = [&](const std::string& prompt) -> Result<TrialAnswer> {
    prompts.push_back(prompt);
    return TrialAnswer{base::contains(prompt, "text of t02") ? "advance_t02" : "unknown", 0.1};
  };
  CHECK(ask_known(a.d.path(), code(), ask, 0)->asked == 0);
  CHECK(prompts.empty());
  auto r = ask_known(a.d.path(), code(), ask, 0.35);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->asked == 2);  // two files for $0.20, two tasks, then the sum is spent
  CHECK(r->usd == doctest::Approx(0.4));
  CHECK(base::contains(r->stopped, "1 tasks are left"));
  r = ask_known(a.d.path(), code(), ask, 1);
  REQUIRE(r);
  CHECK(r->asked == 1);
  CHECK(prompts.size() == 5);
  tasks = *load_tasks(a.d.path());
  CHECK_FALSE(tasks[0].known);
  CHECK(tasks[1].known);
  const auto j = a.file("known.json");
  CHECK(j["share"] == 0.0);
  CHECK(j["files"].size() == 2);
  CHECK(j["usd"] == doctest::Approx(0.5));
}
