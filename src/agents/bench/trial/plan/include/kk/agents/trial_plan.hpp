#pragma once
// A trial (docs/adr/0095): tasks out of the history of a repository, solved by several sides; whatever could be bent to the
// result is announced and closed by sums before the first run. Its folder:
//   trial.json PREREG.md prompts/      what is announced                                        prereg.sha256
//   base/                              the repository at the base commit: its cards are written there
//   cards/                             those cards, for the copies of the sides that have them  cards.sha256
//   tasks.json selection.md checks/    the tasks, and why the other commits are none            selection.sha256
//   formulas.json                      the tasks in the words of the project                    formulas.sha256
//   navigation.json runs/ REPORT.md    what came out
//   DEVIATIONS.md                      what was changed after it was announced, and why
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::agents {

struct TrialSide {
  std::string name;     // A: an agent alone. B: it has Karkas. G: it has another index of the code. K: an orchestrator that sees
                        // guarantees and no code, its workers one block each. K1: an agent that may search the guarantees
  std::string model;    // "" = that of the trial
  std::string worker;   // K: the model of the workers, "" = `model`
  std::string mcp;      // G: the settings of its servers, a file; "{dir}" in it is the copy
  std::string prepare;  // G: a command run in the copy before the agent starts: it builds the index
  [[nodiscard]] bool has_cards() const { return name == "B" || name == "K" || name == "K1"; }
};

// What has to come out for the next stage of the plan. A person may set other numbers before they are announced.
struct TrialGate {
  double hit_any = 0.70, hit_3 = 0.50, alone = 0.35;  // of the tasks: the place is found, among the first three, first without an equal
  double recall_add = 0.70;                           // of the blocks, tasks that add something
  double cause = 0.60;                                // of the bugs: the first place after a model read the suspects
  double found = 6;                                   // blocks in an answer, the median
  double seen = 2000;                                 // tokens an orchestrator reads to know where, the median
  double worse = 0.05;                                // K may solve that much less than A
  double cost = 0.8, time = 1.2;                      // K against A
  double pays_after = 30;                             // tasks until the formulas are paid
};

struct TrialPlan {
  std::string name;
  std::string repository;  // its folder
  std::string base, last;  // the cards are of `base`, the tasks are the commits after it up to `last`
  std::vector<TrialSide> sides;
  std::string model = "sonnet";
  std::string auth = "api";  // api: ANTHROPIC_API_KEY | subscription: the login of Claude Code
  int reps = 3;
  std::uint64_t seed = 1;
  int tasks_least = 24, tasks_most = 30;
  double area_share = 0.5;  // most of the tasks that may lie in one area
  std::string check;        // the command that builds a copy and runs its tests
  int check_minutes = 20, run_minutes = 60;
  double run_usd = 5;                 // the most one run may cost
  std::int64_t run_tokens = 170'000;  // what one run takes, until runs were measured
  std::vector<std::string> profiles = {"v1.1", "legacy", "v1.1-closure", "v1.1-rules", "v1.1-impl"};  // of the search; the first is the one that counts
  TrialGate gate;

  [[nodiscard]] const TrialSide* side(const std::string& of) const;
};
Result<TrialPlan> load_plan(const std::filesystem::path& dir);
VoidResult save_plan(const std::filesystem::path& dir, const TrialPlan& plan);
// What a run could not start with; empty when nothing is.
std::vector<std::string> wrong_with(const TrialPlan& plan);

struct TrialTask {
  std::string id;      // "t01"
  std::string commit;  // the one that solved it: its parent is where every side starts
  std::string title;   // of the commit
  std::string kind;    // add | change | repair
  std::string text;    // what every side is told
  bool human_text = false;         // a person wrote the text, the commit said too little
  std::vector<std::string> truth;  // the blocks that had to change
  std::vector<std::string> functions, outside;  // the functions; files of no block
  std::string area;                // where most of it lies: a block below the root
  std::vector<std::string> tells;  // names of changed files and functions the text gives away
  std::vector<std::string> tests;  // files with tests the commit changed: the hidden check
  std::string check;               // checks/<id>.sh when a person wrote one
  std::string only_search;         // why it says nothing of a whole run: no check, or one that proves nothing
  bool known = false;              // the model names what was changed without having seen the repository
};
// What a model said that was asked by the stand itself.
struct TrialAnswer {
  std::string text;
  double usd = 0;
};

Result<std::vector<TrialTask>> load_tasks(const std::filesystem::path& dir);
VoidResult save_tasks(const std::filesystem::path& dir, const std::vector<TrialTask>& tasks);

}  // namespace kk::agents
