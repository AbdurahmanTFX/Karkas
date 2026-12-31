#pragma once
// Delegation support for a session that hands a block to a smaller model (docs/adr/0018):
// the brief carries everything Karkas knows about the block, with the parts only the delegating
// model can write marked [fill]; the review gathers what has to be checked before accepting.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// The brief for the subagent of `block`: the subagent and its model, [fill] lines (task, spec
// with concrete numbers, done-when), the card (purpose, files, contract, guarantees), the api of
// the blocks it may use, what not to touch, project rules, how to build and test, the report.
// `task` (optional) is put into the task line as a start.
// With a role (docs/adr/0126, project/roles.hpp) the order is whole for a subagent that knows nothing else: who it is, what it may
// change, what it gives back; no model is named. A role that changes neither code nor tests works on a group too, and on the project
// (block ""). Neither a block nor a role: the roles there are.
Result<std::string> make_brief(const std::filesystem::path& root, const project::Schema& schema, const project::Config& cfg,
                                   const analysis::Snapshot& snap, const std::vector<analysis::RunRow>& runs,
                                   std::string_view block, std::string_view task = "", std::string_view role = "");

// What to check before accepting the work on `block`: its guarantees as a checklist, the changed
// files (git; files outside the block flagged), the diff of the block's files (first lines), KSL
// and drift issues of the block, its test status.
Result<std::string> make_review(const std::filesystem::path& root, const project::Schema& schema,
                                    const analysis::Snapshot& snap, std::string_view block);

}  // namespace kk::agents
