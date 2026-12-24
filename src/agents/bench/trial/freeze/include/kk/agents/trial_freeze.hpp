#pragma once
// What was announced of a trial stays as it was (docs/adr/0095): each stage is closed by the sums of its files before the next
// one begins, and a change after that is written down with its reason, never taken back.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::agents {

// prereg (trial.json, PREREG.md, prompts/), cards (cards/), selection (tasks.json, selection.md, checks/), formulas
// (formulas.json), in this order: the cards are written before anybody saw the tasks.
const std::vector<std::string>& trial_stages();

// Writes <stage>.sha256, as `sha256sum -c` reads it. An error when an earlier stage is open, when there is nothing to close, or
// when it is closed already.
VoidResult freeze(const std::filesystem::path& dir, const std::string& stage);
[[nodiscard]] bool is_frozen(const std::filesystem::path& dir, const std::string& stage);
// "cards/lib/block.ksl: changed", "tasks.json: gone", "checks/t01.sh: new" of the stages that are closed.
std::vector<std::string> changed_since(const std::filesystem::path& dir);
// An error unless the stages up to this one are closed and their files are as they were.
VoidResult expect_frozen(const std::filesystem::path& dir, const std::string& stage);

// A file of a closed stage had to change: the day, the files and the reason go to DEVIATIONS.md, the stage gets new sums.
VoidResult deviate(const std::filesystem::path& dir, const std::string& stage, const std::string& why);
std::vector<std::string> deviations(const std::filesystem::path& dir);  // a line each

}  // namespace kk::agents
