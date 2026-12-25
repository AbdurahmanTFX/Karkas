#include <doctest/doctest.h>

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/agents/trial_report.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/support.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::agents;
using base::contains;
using nlohmann::json;

namespace {

TrialTask task(const std::string& id, const std::string& kind, std::vector<std::string> truth) {
  TrialTask t;
  t.id = id;
  t.title = "title of " + id;
  t.kind = kind;
  t.text = "text of " + id;
  t.truth = std::move(truth);
  t.area = "io";
  t.commit = "c" + id;
  return t;
}

struct Trial {
  Trial() {
    plan.name = "toy";
    plan.repository = "/repo";
    plan.base = "abc";
    plan.last = "def";
    plan.check = "make test";
    plan.tasks_least = 2;
    plan.sides = {{.name = "A"}, {.name = "K", .model = "opus", .worker = "haiku"}, {.name = "K1"}};
    tasks = {task("t01", "repair", {"io.read"}), task("t02", "add", {"io.fse", "io.read"}), task("t03", "repair", {"fog"})};
    save();
  }
  void save() const {
    REQUIRE(save_plan(d.path(), plan));
    REQUIRE(save_tasks(d.path(), tasks));
  }
  void run(const std::string& task, const std::string& side, int rep, bool passed, int tokens, double usd, double seconds, const std::string& invalid = {}, int seen = 0) const {
    const json j = {{"schema", "karkas.trial.run/1"}, {"task", task}, {"side", side}, {"rep", rep}, {"passed", passed}, {"invalid", invalid}, {"usd", usd}, {"seconds", seconds}, {"seen", seen}, {"turns", 7},
                    {"tokens", {{side == "K" ? "opus" : "sonnet", {{"input", 0}, {"output", tokens / 10}, {"cache_read", tokens - tokens / 10}, {"cache_write", 0}}}}}};
    test::write(d / ("runs/" + task + "-" + side + "-" + std::to_string(rep) + (invalid.empty() ? "" : ".invalid-1") + ".json"), j.dump());
  }
  // K takes half of what A takes, the translator's 1K a task counted; writing the cards took 200K.
  void runs() const {
    test::write(d / "cards/cost.json", R"({"usd": 2.5, "input": 150000, "output": 50000, "cache_read": 0, "cache_write": 0})");
    test::write(d / "formulas.json", R"js({"usd": 0.03, "tokens": 3000, "questions": [{"id": "t03", "formula": "repair: verifies(frame)"}]})js");
    for (const auto& [id, of_a, a_solves] : {std::tuple("t01", 100'000, true), {"t02", 200'000, false}, {"t03", 100'000, true}}) {
      run(id, "A", 1, a_solves, of_a, of_a / 1e5, 100);
      run(id, "K", 1, true, of_a / 2 - 1000, of_a / 2e5 - 0.01, 150, {}, 1500);
    }
    run("t03", "K", 2, false, 900'000, 3, 100, "the orchestrator read code: Read a.cpp");
  }
  TrialReport report() const {
    const auto r = report_of(d.path());
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    return *r;
  }
  test::TempDir d{"trialreport"};
  TrialPlan plan;
  std::vector<TrialTask> tasks;
};

TrialVerdict verdict(const TrialReport& r, const std::string& what) {
  const auto it = std::ranges::find(r.gate, what, &TrialVerdict::what);
  REQUIRE_MESSAGE(it != r.gate.end(), what);
  return *it;
}

std::string card(const std::string& id, const std::string& lines) { return "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  any\n" + lines; }

// io.read decodes, io.fse builds what it reads with; nobody wrote what fog guarantees.
guarantees::Book cards() {
  const test::CodeProject p({{"words.ksl", test::words_ksl("type data \"anything\"\ntype table is=data \"what symbols are read with\"\ntype frame is=data \"a frame\"\n")},
                             {"io/block.ksl", "@block io\npurpose reads things\nkind    group\n"},
                             {"io/fse/block.ksl", card("io.fse", "fn      build_table(n) -> int\npart    table build_table\ngive    table.G1 builds(table) ev=build_table\n")},
                             {"io/fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
                             {"io/fse/impl/fse.cpp", "#include \"fse.hpp\"\nint build_table(int n) { return n; }\n"},
                             {"io/read/block.ksl", card("io.read", "fn      read_frame(n) -> int\ncall    io.fse:build_table\npart    frame read_frame\ngive    frame.G1 decodes(frame) ev=read_frame\n"
                                                                   "need    frame.A1 builds(table) by=io.fse:table.G1\n")},
                             {"io/read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
                             {"io/read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n); }\n"},
                             {"fog/block.ksl", card("fog", "")},
                             {"fog/impl/fog.cpp", "int lost(int n) { return n; }\n"}});
  auto s = p.schema();
  auto g = analysis::build_units(s, test::CodeProject::facts(s));
  return {std::move(s), std::move(g)};
}

}  // namespace

TEST_CASE("trial: the announcement names the sides, the rules and every threshold of the plan") {
  Trial t;
  t.plan.gate.hit_3 = 0.55;
  t.plan.gate.pays_after = 40;
  t.plan.seed = 77;
  const auto text = announcement(t.plan, "0.4.0");
  for (const auto* s : {"Karkas 0.4.0", "cards at `abc`", "- **A**: Claude Code with its own tools, model sonnet", "an orchestrator (model opus)", "sends workers (model haiku)", "- **K1**", "seed 77",
                        "a side that starts the program of another one does not count", "`make test`", "| among the first three | at least 55 % |", "| paid after | at most 40 tasks |", "v1.1, legacy, v1.1-closure", "| H6 |", "3 times"}) {
    CHECK_MESSAGE(contains(text, s), s);
  }
  CHECK_FALSE(contains(text, "**B**"));
  CHECK_FALSE(contains(text, "**G**"));
}

TEST_CASE("trial: a plan corrected after it was announced, or a program that tells its models something else, is noticed") {
  Trial t;
  CHECK_FALSE(not_as_announced(t.d.path(), "0.4.0").empty());
  REQUIRE(announce(t.d.path(), "0.4.0"));
  CHECK(not_as_announced(t.d.path(), "0.4.0").empty());
  CHECK(contains(test::read(t.d / "prompts/translator.txt"), "words"));
  test::write(t.d / "PREREG.md", test::read(t.d / "PREREG.md") + "The repository was made after the models were trained.\n");
  CHECK(not_as_announced(t.d.path(), "0.4.0").empty());
  t.plan.gate.alone = 0.2;
  t.save();
  CHECK(not_as_announced(t.d.path(), "0.4.0").size() == 1);
  REQUIRE(announce(t.d.path(), "0.4.0"));
  CHECK(not_as_announced(t.d.path(), "0.4.0").empty());
  CHECK(contains(test::read(t.d / "PREREG.md"), "made after the models were trained"));
  CHECK(contains(test::read(t.d / "PREREG.md"), "| first, alone | at least 20 % |"));
  CHECK(not_as_announced(t.d.path(), "0.5.0").size() == 1);
  test::write(t.d / "prompts/trial_worker.txt", "Be quick.\n");
  CHECK(not_as_announced(t.d.path(), "0.4.0") == std::vector<std::string>{"prompts/trial_worker.txt is not what this program tells its models"});
}

TEST_CASE("trial: the search answers the formulas of the tasks by every announced profile") {
  Trial t;
  const auto b = cards();
  CHECK(contains(search_tasks(t.d.path(), b).error().message, "karkas trial formulas"));
  test::write(t.d / "formulas.json", R"js({"questions": [{"id": "t01", "formula": "repair: decodes(frame)", "truth": ["io.read"]},
                                                        {"id": "t02", "formula": "add: builds(table)", "truth": ["io.fse", "io.read"]},
                                                        {"id": "t03", "formula": "repair: decodes(frame)", "truth": ["fog"]}]})js");
  REQUIRE(search_tasks(t.d.path(), b));
  const auto j = json::parse(test::read(t.d / "navigation.json"));
  REQUIRE(j["profiles"].size() == 5);
  CHECK(j["profiles"][0]["profile"] == "v1.1");
  CHECK(j["profiles"][1]["profile"] == "legacy");
  REQUIRE(j["profiles"][0]["answers"].size() == 3);
  CHECK(j["profiles"][0]["answers"][0]["alone"] == true);
  CHECK(j["profiles"][0]["answers"][2]["low"] == 0);

  const auto r = t.report();
  CHECK(verdict(r, "found at all").got.starts_with("67 % (2 of 3"));
  CHECK(verdict(r, "found at all").holds == false);  // 70 % were announced
  CHECK(verdict(r, "among the first three").holds == true);
  CHECK(verdict(r, "blocks in an answer, median").holds == true);
  CHECK(contains(r.text, "| t03 title of t03 | repair | fog | **not found** |"));
  CHECK(contains(r.text, "- t03 (fog): no guarantee of these blocks answers the formula. The formula: `repair: decodes(frame)`"));
  CHECK(contains(r.text, "H4: among the first three only by v1.1"));
}

TEST_CASE("trial: what was not measured is no threshold reached") {
  Trial t;
  const auto r = t.report();
  CHECK(r.gate.size() == 11);
  for (const auto& v : r.gate) {
    CAPTURE(v.what);
    CHECK_FALSE(v.holds.has_value());
    CHECK(v.got == "not measured");
  }
  CHECK(contains(r.text, "0 of 11 thresholds reached, 0 missed, 11 not measured. The gate cannot be judged before the rest is measured."));
}

TEST_CASE("trial: a file a person broke stops the report with its reason") {
  for (const auto& [file, text] : {std::pair("cards/cost.json", R"({"usd": "much"})"), {"known.json", R"({"share": "all"})"}, {"navigation.json", R"({"profiles": [{"profile": "v1.1", "answers": [{"id": "t01", "low": "first"}]}]})"}}) {
    CAPTURE(file);
    const Trial t;
    test::write(t.d / file, text);
    const auto r = report_of(t.d.path());
    REQUIRE_FALSE(r);
    CHECK(contains(r.error().message, "a file of the trial cannot be read"));
  }
}

TEST_CASE("trial: K against A, with the marking and without it") {
  Trial t;
  t.runs();
  const auto r = t.report();
  auto is = [&](const std::string& what, const std::string& got, bool holds) {
    const auto v = verdict(r, what);
    CAPTURE(what);
    CHECK(v.got == got);
    CHECK(v.holds == holds);
  };
  is("tokens, K with the marking to A", "1.00 (without it 0.50)", false);
  is("the marking is paid after", "3 tasks", true);
  is("time, K to A", "1.50", false);
  is("tokens read to know where, median", "1500", true);
  is("solved, K less A", "+33 points (+0 to +67)", true);
  CHECK(contains(r.text, "- H2: K takes 0.50 of the tokens of A (0.50 to 0.50"));
  CHECK(contains(r.text, "0.50 of its money, over 3 tasks"));
  CHECK_FALSE(contains(r.text, "H6"));  // K1 never ran
  CHECK(contains(r.text, "| K | 3 | 3 | 100 % | 50K |"));
  CHECK(contains(r.text, "| 1 ($3.00) |"));  // a run that does not count is named with its price
  CHECK(contains(r.text, "K saves 67K tokens a task against A: the cards are paid after 3 tasks"));
  CHECK(contains(r.text, "| t02 title of t02 | 0/1 200K | 1/1 100K | |"));
  CHECK(contains(r.text, "The gate does not hold as announced"));
}

TEST_CASE("trial: a side that takes more is never paid") {
  Trial t;
  t.runs();
  for (const auto* id : {"t01", "t02", "t03"}) t.run(id, "K", 1, false, 400'000, 4, 100);
  const auto r = t.report();
  CHECK(verdict(r, "the marking is paid after").got == "never: K takes no less than A");
  CHECK(verdict(r, "the marking is paid after").holds == false);
  CHECK(verdict(r, "solved, K less A").holds == false);
  CHECK(contains(r.text, "the cards are paid never"));
}

TEST_CASE("trial: what the model read for the causes belongs to the price of the cards") {
  Trial t;
  t.runs();
  test::write(t.d / "causes.json", R"({"usd": 0.1, "tokens": 133333, "causes": []})");
  const auto r = t.report();
  CHECK(verdict(r, "tokens, K with the marking to A").got == "1.33 (without it 0.50)");
  CHECK(verdict(r, "the marking is paid after").got == "5 tasks");
}

TEST_CASE("trial: as many solved as A is not enough while the interval reaches below the threshold") {
  Trial t;
  t.runs();
  t.run("t03", "K", 1, false, 49'000, 0.49, 150);
  const auto v = verdict(t.report(), "solved, K less A");
  CHECK(v.got.starts_with("+0 points (-"));
  CHECK(v.holds == false);
}

TEST_CASE("trial: a place shared with others counts by the last of them") {
  Trial t;
  test::write(t.d / "navigation.json", R"({"profiles": [{"profile": "v1.1", "answers": [{"id": "t01", "low": 2, "high": 5, "found": 6, "recall": 1}, {"id": "t02", "low": 1, "high": 3, "found": 3, "recall": 1},
                                                                                      {"id": "t03", "low": 3, "high": 3, "found": 3, "recall": 1}]}]})");
  const auto r = t.report();
  CHECK(verdict(r, "among the first three").got.starts_with("67 % (2 of 3"));
  CHECK(contains(r.text, "- t01 (io.read): found, but at place 2..5 of 6."));
}

TEST_CASE("trial: the cause of a bug counts when the first place a model named had to change") {
  Trial t;
  test::write(t.d / "causes.json", R"({"usd": 0.1, "tokens": 5000, "causes": [{"id": "t01", "parts": ["io.read:frame", "io.fse"]}, {"id": "t03", "parts": ["io.read:frame"]}]})");
  const auto v = verdict(t.report(), "the cause of a bug first, after reading");
  CHECK(v.got == "50 % (1 of 2)");
  CHECK(v.holds == false);
}

TEST_CASE("trial: the report says what limits it") {
  Trial t;
  t.plan.tasks_least = 24;
  t.tasks[0].human_text = true;
  t.tasks[1].known = true;
  t.tasks[2].only_search = "the check passes before the change";
  t.save();
  test::write(t.d / "DEVIATIONS.md", "# Changed after it was announced\n\n- 2026-12-23, cards: one card was empty (cards/fog/block.ksl: changed)\n");
  const auto text = t.report().text;
  CHECK(contains(text, "3 tasks instead of the announced 24"));
  CHECK(contains(text, "1 texts were written by a person"));
  CHECK(contains(text, "1 tasks the model knew without the code"));
  CHECK(contains(text, "3 tasks, 1 of them for the search only"));
  CHECK(contains(text, "one card was empty"));
}
