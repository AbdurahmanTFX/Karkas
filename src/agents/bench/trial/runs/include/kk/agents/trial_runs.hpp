#pragma once
// The runs of a trial (docs/adr/0095): every task by every side, so many times, in the order the seed decided, each in a copy of
// its own and judged by the hidden check. What they will cost is said first; a person allows a sum, and nothing starts that could
// go above it.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "kk/agents/bench.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/base/error.hpp"
#include "kk/project/config.hpp"

namespace kk::agents {

struct TrialRun {
  std::string task, side;
  int rep = 1;
  std::string date;
  bool passed = false;
  std::string invalid;  // why it does not count: the service failed, the orchestrator read code, a side used the program of another
  double usd = 0, seconds = 0;
  std::map<std::string, ModelTokens> tokens;  // by model
  int turns = 0, dispatched = 0;
  int seen = 0;                    // tokens read to know where, K and K1
  std::map<std::string, int> tools;
  std::vector<std::string> outside;         // K: files of other blocks its workers looked into
  std::vector<std::string> changed, added;  // files
  std::string check_tail;          // why the check failed
  std::vector<std::string> notes;
  [[nodiscard]] std::int64_t all_tokens() const;
  [[nodiscard]] std::string name() const;  // "t01-K-2"
};
// runs/ of the trial, or rehearsal/: those that count and, with `invalid`, those that do not.
Result<std::vector<TrialRun>> load_runs(const std::filesystem::path& dir, bool rehearsal = false, bool invalid = false);

struct TrialOptions {
  std::vector<std::string> sides, tasks;  // none: all
  int reps = 0;                           // 0: those of the plan
  double allowed_usd = 0;                 // what a person allowed for this call
  bool rehearsal = false;                 // two tasks, one run of each side: do they all work? Its numbers count nowhere
  bool keep = false;                      // the copies stay
  std::filesystem::path karkas, work;
  std::function<void(const std::string&)> say;
};

struct TrialBill {
  int runs = 0, done = 0;     // to do, there already
  double most_usd = 0;        // every run at the most it may cost
  double likely_usd = 0;      // by the medians of the runs there are
  double likely_tokens = 0;
  int unmeasured = 0;         // runs of sides nobody has seen run: the guess of the plan stands for their tokens
};
Result<TrialBill> bill_of(const std::filesystem::path& dir, const TrialOptions& o);
std::string to_text(const TrialBill& b);

struct TrialOutcome {
  std::vector<TrialRun> runs;  // of this call
  int left = 0;
  std::string stopped;  // why there are some left
  double usd = 0;
};
// Runs that are there are not repeated. An error when the trial is not closed up to its formulas or something changed since.
Result<TrialOutcome> run_trial(const std::filesystem::path& dir, const TrialOptions& o, const project::Config& cfg);

}  // namespace kk::agents
