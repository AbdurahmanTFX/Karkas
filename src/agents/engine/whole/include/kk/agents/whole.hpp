#pragma once
// One agent over many blocks: the repair of a project that does not build (docs/adr/0085), the builder of a small one
// (docs/adr/0092), who tries to break the repair of a bug (docs/adr/0100), and the judgement of the whole project that says
// whether a ticket may close.
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// What the check of the whole project says about a ticket that wants to end.
struct Verdict {
  bool checked = false;             // false: the check could not run, `error` says why
  std::string error;
  build::TestRun run;
  std::vector<std::string> open;    // what has to be fixed before the ticket closes
  std::vector<std::string> before;  // what is wrong but was so before the ticket, or lies outside its scope
  // Why nobody knows whether the project is whole: its check did not end, and before the ticket it did not either (docs/adr/0100).
  std::string unchecked;
  [[nodiscard]] std::vector<std::string> all() const {  // what a session can make better, line by line
    auto out = open;
    out.insert(out.end(), run.errors.begin(), run.errors.end());
    return out;
  }
};

// `changed`: the blocks this ticket changed, `api_changed` those whose api/ the repair changed; `build_ticket`: the
// request is the build itself, so every block counts.
Verdict judge(Desk& desk, const build::TestRun& run, const build::Baseline& before, const std::vector<std::string>& scope,
              const std::set<std::string>& changed, const std::set<std::string>& api_changed, bool build_ticket);

// What the pages load in vain now: a ticket answers for what it adds to it (docs/adr/0086).
std::set<std::string> page_faults(Desk& desk);

// The tier of the one agent that takes these blocks (none = all of the project) together; nullopt: every block its own. Together
// go, outside C/C++, few blocks with not too much code, none with a tool or a person of its own, all with the same model.
std::optional<std::string> one_session(Desk& desk, const project::Schema& s, const std::vector<std::string>& blocks);

// One session of the agent that writes a small project, or a few blocks that change together, as a whole. `keep`: tests that show what is
// still broken; they stay as they are (docs/adr/0100).
LeafOutcome run_builder(Desk& desk, const std::string& tid, const std::string& task, const std::vector<std::string>& scope,
                        const std::string& tier, int attempt, const std::string& history, bool new_program,
                        const LeafToolHost::ApproveNow& approve_now, const std::vector<std::string>& keep = {});

// One session of the agent that works on every block at once. `missing`: headers the program could not write.
LeafOutcome run_repair(Desk& desk, const std::string& tid, const Verdict& v, const std::vector<std::string>& scope,
                       const std::string& tier, int attempt, const std::string& why,
                       const std::vector<std::string>& missing, const std::string& history,
                       const LeafToolHost::ApproveNow& approve_now, const std::vector<std::string>& keep = {});

// What the one who tries to break the repair of a bug is told (docs/adr/0100).
struct RepairLook {
  std::vector<std::string> blocks;  // the ones the repair changed
  std::vector<std::string> changed;  // the files it changed, from the project root
  std::string said;                 // the cause and the repair, in the words of its author
  std::string diff;                 // what the repair changed, line by line
  std::string earlier;              // what came of the looks before this one
  std::vector<std::string> keep;    // tests that were there: they stay as they are
  bool tests = true;                // false: no command of the project runs a test of these blocks, the look is one with the eyes
  std::string tier;
  int no = 1;
};

// One session of the tester that tries to break a repair: it reads the whole project and writes nothing but tests of the changed blocks.
LeafOutcome run_repair_tester(Desk& desk, const std::string& tid, const RepairLook& look);

}  // namespace kk::agents
