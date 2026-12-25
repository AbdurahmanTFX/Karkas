#pragma once
// The agent loop (9.4): request → tool_use → tool_result → ... until a terminal tool,
// the step limit, the token budget or the timeout. Every step goes to the run journal,
// the total to the runs table.
#include "kk/agents/types.hpp"
#include "kk/project/config.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;
class Index;
}  // namespace kk::analysis

namespace kk::agents {

class AgentRunner {
 public:
  AgentRunner(fs::path project_root, const project::Config& cfg, ProviderFactory providers, analysis::Index* idx);
  AgentResult run(const AgentSpec& spec, IToolHost& host);

 private:
  fs::path root_;
  const project::Config& cfg_;
  ProviderFactory providers_;
  analysis::Index* idx_;
};

// The tier's model name and provider from the config ("" when the tier is missing).
const project::ModelTier* tier_config(const project::Config& cfg, const std::string& tier);

}  // namespace kk::agents
