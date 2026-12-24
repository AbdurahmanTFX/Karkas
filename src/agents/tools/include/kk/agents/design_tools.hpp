#pragma once
// The tools of the designer (docs/adr/0093): after the work of a ticket, it looks at screenshots of the program as a human would and
// names what is wrong with the picture. It writes no file of the project: its tools take screenshots, read the code
// and report; what it finds goes to the worker of the block, or to the builder of a small project.
#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/build/screenshot.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

struct DesignDefect {
  std::string block;  // the block whose code draws it
  std::string what;   // what is wrong, as the human would see it
  std::string shot;   // the screenshot it is seen on ("" = all)
};

struct DesignReport {
  std::string status;  // ok | defects | unseen | failed
  std::string summary;
  std::vector<DesignDefect> defects;
};

class DesignToolHost final : public IToolHost {
 public:
  static constexpr int kMaxShots = 8;  // screenshots of one look
  // `dir`: where its screenshots go (absolute, under .karkas/design/); `prefix`: the start of their names ("1-" for the
  // first look of a ticket).
  DesignToolHost(const project::Schema& schema, build::ShotTarget target, fs::path dir, std::string prefix);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] std::vector<std::string> reads() const override { return reads_; }
  // The screenshots taken, absolute, in order.
  [[nodiscard]] const std::vector<fs::path>& shots() const { return shots_; }
  // Its report, once it reported.
  [[nodiscard]] const std::optional<DesignReport>& report() const { return report_; }

 private:
  ToolOutcome screenshot(const nlohmann::json& in);
  ToolOutcome finish(const nlohmann::json& in);
  Sandbox sb_;
  build::ShotTarget target_;
  fs::path dir_;
  std::string prefix_;
  std::set<std::string> blocks_;  // blocks with code: what a defect may name
  std::vector<fs::path> shots_;
  std::vector<std::string> reads_;
  std::optional<DesignReport> report_;
  int failed_shots_ = 0;
};

}  // namespace kk::agents
