#pragma once
// The tools of karkas adapt (docs/adr/0061).
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// karkas adapt (docs/adr/0061): the architect makes an imported group meaningful. Agent mode: view, the
// block cards and read_file of the code of the blocks inside the group (read-only); direct mode: nothing but the
// terminal submit_adaptation (the context has what it needs).
class AdaptToolHost final : public IToolHost {
 public:
  AdaptToolHost(analysis::Index& idx, const project::Schema& schema, std::string group, bool direct);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] std::vector<std::string> reads() const override { return reads_; }
  [[nodiscard]] const std::string& script() const { return script_; }
  [[nodiscard]] const std::string& guarantees() const { return guarantees_; }
  [[nodiscard]] const std::string& report() const { return report_; }

 private:
  analysis::Index& idx_;
  std::filesystem::path root_;
  std::string group_;  // "" = the top level
  bool direct_ = false;
  std::set<std::string> files_;  // project-relative files of the blocks inside the group
  std::vector<std::string> reads_;
  std::string script_, guarantees_, report_;
};

}  // namespace kk::agents
