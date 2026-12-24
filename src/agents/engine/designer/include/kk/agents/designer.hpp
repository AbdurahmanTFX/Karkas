#pragma once
// The designer at the end of a work (docs/adr/0093): it looks at screenshots of the program, what it finds goes to the code, and
// it looks again. Its tools are in design_tools.hpp.
#include <functional>
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/model.hpp"

namespace kk::agents {

struct DesignRounds {
  std::vector<project::ResultLine> lines;  // "designer: ..." notes, the fixes and their files
  models::Tokens tokens;
  double cost = 0;
  bool cancelled = false;
  bool fixed = false;  // a fix changed files: the project is checked again
  std::string broken;  // after a fix the project is not whole: what keeps it
};

// The designer looks; what it finds is fixed and it looks again, at most two times. `check` says after a fix what keeps the
// project from being whole ("" = it is), which ends the rounds. `limit`: the blocks the human kept the ticket to.
DesignRounds design_rounds(Desk& desk, const std::string& tid, const std::string& request, const std::vector<std::string>& limit,
                           const std::function<std::string()>& check, const LeafToolHost::ApproveNow& approve_now);

// The designer at the end of implement: the rounds as text lines, "" while it is switched off; `check` as above, `broken` gets
// what it said last.
std::string design_after_implement(Desk& desk, const std::string& idea, const std::function<std::string()>& check, std::string* broken);

}  // namespace kk::agents
