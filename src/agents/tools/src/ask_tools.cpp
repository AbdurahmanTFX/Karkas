#include "kk/agents/ask_tools.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/tool_defs.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

AskToolHost::AskToolHost(analysis::Index& idx, const project::Schema& schema, std::string block) : idx_(idx), block_(std::move(block)) {
  const auto* b = schema.find(block_);
  leaf_ = b != nullptr && b->has_code();
  if (leaf_) sb_.emplace(schema, block_, Role::Worker);
}

std::vector<Tool> AskToolHost::tools() const {
  std::vector<Tool> out;
  if (leaf_) {
    for (const char* n : {"read_file", "list_dir", "grep"}) out.push_back(tool_def(n));
  } else {
    for (const char* n : {"view", "neighbors", "status", "probes"}) out.push_back(tool_def(n));
  }
  out.push_back(tool_def("answer"));
  return leaf_ ? in_own_folders(std::move(out), sb_->dirs()) : out;
}

ToolOutcome AskToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (c.name == "answer") return done("answered");
  if (!leaf_) {
    if (auto q = query_tool(idx_, c.name, in, block_)) return *q;
    return err("unknown tool " + c.name);
  }
  if (c.name == "read_file" || c.name == "list_dir" || c.name == "grep") {
    struct NoTests final : build::ITestService {
      Result<build::TestRun> build_and_test(const std::vector<std::string>&, bool) override { return kk::fail("ask", "not available"); }
    } none;
    LeafToolHost h(*sb_, Role::Worker, none, {});
    return h.call(c);
  }
  return err("unknown tool " + c.name);
}

}  // namespace kk::agents
