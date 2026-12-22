#pragma once
// The working copies of a trial (docs/adr/0095): the repository as it was at a commit, without what came later; what a side did
// in its copy, as a patch; the hidden check of a task over such a patch.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

// A repository of its own with one commit: whoever works there cannot look up how it was solved. `to` must not be there yet.
VoidResult copy_at(const std::filesystem::path& repository, const std::string& commit, const std::filesystem::path& to);
// The cards and whatever else the side starts with are not its work: they are committed before it begins.
VoidResult lay_over(const std::filesystem::path& copy, const std::filesystem::path& cards);
VoidResult begin_work(const std::filesystem::path& copy);

struct TrialChange {
  std::string patch;                        // against the commit of the repository; without the cards and the files of the stand
  std::vector<std::string> changed, added;  // files, without what the project ignores
};
Result<TrialChange> change_in(const std::filesystem::path& copy);

struct TrialCheck {
  bool passed = false;
  double seconds = 0;
  std::string tail;  // of the output, or why it could not run
};
// A fresh copy of the code before the task, the patch, the tests of the commit that solved it, the command of the plan (or the
// script a person wrote for the task). `work` is the folder for the copy.
Result<TrialCheck> hidden_check(const TrialPlan& plan, const std::filesystem::path& dir, const TrialTask& task, const std::string& patch, const std::filesystem::path& work);
// A check that proves something fails before the change and passes after it, three times. Why it does not; "" when it does.
Result<std::string> wrong_with_check(const TrialPlan& plan, const std::filesystem::path& dir, const TrialTask& task, const std::filesystem::path& work);

// base/ -> cards/: the cards, the dictionary, the settings, and cost.json: what the models took that wrote them.
VoidResult take_cards(const std::filesystem::path& dir);

}  // namespace kk::agents
