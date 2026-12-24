#pragma once
// The tools of a short question to a block (10.5).
#include <optional>
#include <string>
#include <vector>

#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// Short question to a block (10.5): read-only tools + answer.
class AskToolHost final : public IToolHost {
 public:
  AskToolHost(analysis::Index& idx, const project::Schema& schema, std::string block);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;

 private:
  analysis::Index& idx_;
  std::string block_;
  bool leaf_ = false;
  std::optional<Sandbox> sb_;
};

}  // namespace kk::agents
