#pragma once
// The sides of a trial (docs/adr/0095): how each is started on the same task in the same code, and what the log of a run says of
// how it worked. All of them are Claude Code without a window; they differ in what they may see.
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/base/error.hpp"
#include "kk/base/process.hpp"
#include "kk/project/config.hpp"

namespace kk::agents {

struct SideStart {
  std::string marker;            // before the text: no run reads what another one has put into the cache of the service
  std::string formula;           // the task in the words of the project, for those who search the guarantees
  std::filesystem::path copy;    // the code; the cards are there already when the side has them
  std::filesystem::path aside;   // a folder beside it for the settings of the side: the agent does not see them as files of the project
  std::filesystem::path karkas;  // the program that answers for the cards
};
// Writes what the side needs and gives the command line. A: nothing. B: the guide, the subagents and the server of Karkas. G: the
// servers of its own settings. K: an orchestrator that may only search the guarantees and send workers. K1: A and the search.
Result<std::vector<std::string>> start_side(const TrialPlan& plan, const TrialSide& side, const TrialTask& task, const SideStart& s, const project::Config& cfg);
// How every one of them is started in `dir`: with its own environment, and without the key of the API when the trial runs on a
// subscription.
base::RunOptions start_options(const TrialPlan& plan, std::vector<std::string> argv, const std::filesystem::path& dir);
// The programs this side has to do without, by name: Karkas for A and G, the servers of G for the others. In a measurement of
// others the agent found the program it was not told of in 26 of 28 runs (docs/specsearch/competitors.md).
std::set<std::string> foreign_programs(const TrialPlan& plan, const TrialSide& side);

// The same program without a tool and without the code: for what the model knows by itself.
std::vector<std::string> ask_argv(const TrialPlan& plan, const std::string& model, const std::string& prompt, const project::Config& cfg);
// One question so; `empty` is a folder with nothing in it.
Result<TrialAnswer> ask_alone(const TrialPlan& plan, const std::string& prompt, const std::filesystem::path& empty, const project::Config& cfg);

// What a run did, by its log (stream-json).
struct Conduct {
  std::map<std::string, int> tools;    // calls by name, those of the subagents too
  std::set<std::string> programs;      // what the commands started, by name, without the programs of the copy itself
  std::vector<std::string> forbidden;  // K: what the orchestrator did though it must not see code; the run does not count then
  int dispatched = 0;                  // workers sent
  std::vector<std::string> outside;    // K: files a worker looked into that belong to another block than its ticket names
  int seen = 0;                        // K, K1: tokens of the answers of the search and the cards before the work began, estimated
  bool finished = false;               // the log has a result
  std::string answer;                  // the last words of it
  std::string error;                   // the service failed or the limit of the account was reached: the run says nothing
};
// `block_of`: the block of a file of the copy, "" for none.
Conduct conduct_of(std::string_view log, const TrialSide& side, const std::filesystem::path& copy, const std::function<std::string(const std::string& path)>& block_of);

}  // namespace kk::agents
