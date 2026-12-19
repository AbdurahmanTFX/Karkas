#pragma once
// The tools of a short question to a block (10.5).
#include <optional>
#include <string>
#include <vector>

#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/core/schema.hpp"
#include "kk/index/index.hpp"

namespace kk::agents {

// Short question to a block (10.5): read-only tools + answer.
class AskToolHost final : public IToolHost {
 public:
  AskToolHost(index::Index& idx, const core::Schema& schema, std::string block);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;

 private:
  index::Index& idx_;
  std::string block_;
  bool leaf_ = false;
  std::optional<Sandbox> sb_;
};

}  // namespace kk::agents
