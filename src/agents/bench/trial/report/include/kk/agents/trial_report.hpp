#pragma once
// What a trial announces and what it reports (docs/adr/0095).
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/base/error.hpp"
#include "kk/guarantees/book.hpp"

namespace kk::agents {

// The questions, the measures, the thresholds and the rules, as the plan sets them.
std::string announcement(const TrialPlan& plan, const std::string& version);
// PREREG.md with them, prompts/ with what the models are told. What a person wrote below the last line of the program stays.
// They read it, correct trial.json, announce again and close the stage before the first task is chosen.
VoidResult announce(const std::filesystem::path& dir, const std::string& version);
// Why what is written there is not what would run: the plan was corrected and not announced again, the program has changed.
std::vector<std::string> not_as_announced(const std::filesystem::path& dir, const std::string& version);

// The search over the formulas of the tasks by every announced profile, against the cards of the base: navigation.json. No model
// is asked.
VoidResult search_tasks(const std::filesystem::path& dir, const guarantees::Book& base);

struct TrialVerdict {
  std::string what, wanted, got;
  std::optional<bool> holds;  // none: it was not measured
};
struct TrialReport {
  std::vector<TrialVerdict> gate;
  std::string text;  // REPORT.md
};
// From whatever is there: what was not measured is said so and never counts as reached.
Result<TrialReport> report_of(const std::filesystem::path& dir);

}  // namespace kk::agents
