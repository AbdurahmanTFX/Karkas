#pragma once
// The tasks of a trial out of the history of its repository, by a rule that was announced (docs/adr/0095): the commits after the
// base in their order, each taken or left out with a reason. No model is asked, and no search ran yet.
#include <string>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/base/error.hpp"
#include "kk/guarantees/assembly.hpp"

namespace kk::agents {

struct TrialChoice {
  struct Skipped {
    std::string commit, title, why;
  };
  std::vector<TrialTask> tasks;
  std::vector<Skipped> skipped;  // up to the last one that was taken
};
// `base`: the blocks at the base commit. What a commit had to change is read from it, not told by anybody.
Result<TrialChoice> choose_tasks(const TrialPlan& plan, const guarantees::Assembly& base, analysis::ICodeAnalyzer& analyzer);
std::string to_markdown(const TrialPlan& plan, const TrialChoice& c);

}  // namespace kk::agents
