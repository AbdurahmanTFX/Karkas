#pragma once
// The tools of the orchestrator and the navigators (9.3): questions to the schema, no files.
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <memory>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/index.hpp"

namespace kk::agents {

struct SchemaCallbacks {
  std::function<std::string(const std::string& block, const std::string& question)> ask;
  std::function<std::string(const std::string& block)> run_tests;
  // Why a block may not be picked again in this run ("not_here: ..."), empty if it may: a
  // child that already answered is not sent the same ticket twice in one descent.
  std::function<std::string(const std::string& block)> excluded;
  // The blocks the human limited the ticket to (docs/adr/0034, 0072): dispatch and `next` name one of them
  // or a block inside one; none = the whole project.
  std::vector<std::string> limit;
  // Why the agent the human named for the request cannot take it at a block (docs/adr/0072), empty if it can.
  std::function<std::string(const std::string& block)> unfit;
  // Full check of a proposed KSL diff (the same as a worker's proposal); empty if it is fine.
  std::function<std::string(const std::string& diff)> check_change;
  // A feature's orchestrator may plan: dispatch / propose_change take `next` (ADR 0026).
  bool plans = false;
  // The orchestrator's removal_impact checks the code with it (nullptr: only the cards; ADR 0053).
  analysis::ICodeAnalyzer* analyzer = nullptr;
};

class SchemaToolHost final : public IToolHost {
 public:
  // `scope` = "root" for the orchestrator, the group id for a navigator.
  SchemaToolHost(analysis::Index& idx, Role role, std::string scope, SchemaCallbacks cb);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;

 private:
  ToolOutcome dispatch(const nlohmann::json& in) const;
  ToolOutcome propose(const nlohmann::json& in) const;
  analysis::Index& idx_;
  Role role_;
  std::string scope_;
  SchemaCallbacks cb_;
};

// The same for who needs no more than the interface.
std::unique_ptr<IToolHost> schema_tools(analysis::Index& idx, Role role, std::string scope, SchemaCallbacks cb);

}  // namespace kk::agents
