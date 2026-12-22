#pragma once
// What models are asked before the runs of a trial (docs/adr/0095): whether they know the repository or the answers already, the
// tasks in the words of the project, the cause of a bug among the first places the search gives.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "kk/agents/finding_options.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

// A model without a tool and without the code. Finding a place one remembers says nothing of finding it by guarantees.
using AskModel = std::function<Result<TrialAnswer>(const std::string& prompt)>;

struct Familiar {
  struct File {
    std::string path;
    int names = 0, right = 0;  // it was asked for, it said
  };
  std::vector<File> files;
  double usd = 0;
  [[nodiscard]] double share() const;
};
// What some files of the repository define, chosen by the seed. More than a fifth of the names right: it knows the repository.
Result<Familiar> knows_code(const analysis::UnitGraph& code, const std::string& repository, int files, std::uint64_t seed, const AskModel& ask);
// Whether it names a function the task changed that the text of the task does not name.
Result<bool> knows_task(const TrialTask& t, const std::string& repository, const AskModel& ask);

struct TrialAsking {
  int asked = 0;
  std::vector<std::string> failed;  // "t03: why"
  double usd = 0;
  std::string stopped;  // why some tasks were left out
};
// known.json: ten files of the repository, then every task; its mark in tasks.json. What is there already is not asked again.
Result<TrialAsking> ask_known(const std::filesystem::path& dir, const analysis::UnitGraph& code, const AskModel& ask, double allowed_usd);

// The search over the cards of the base: Engine::look of the project in base/.
using FindTask = std::function<Result<Found>(const FindingOptions&)>;
// formulas.json: every task said by a translator that sees neither the code nor the cards. What is there already is kept; no new
// task is asked about once `allowed_usd` is spent.
Result<TrialAsking> say_tasks(const std::filesystem::path& dir, const FindTask& find, double allowed_usd);
// causes.json: of every bug the parts a model names after it read the first ones the search gave for its formula.
Result<TrialAsking> name_causes(const std::filesystem::path& dir, const FindTask& find, double allowed_usd);

}  // namespace kk::agents
