#pragma once
// What the assistant of the chat can do (docs/adr/0098): the steps of the engine, the commands of the chat, the files of the project
// to read, and the tools the application lends. A step returns when its work is done.
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/talk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

class AssistantTools final : public IToolHost {
 public:
  AssistantTools(Desk& desk, const TalkOptions& options, const project::Schema& schema);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  void said(const std::string& text) override;
  [[nodiscard]] std::vector<std::string> reads() const override { return files_->reads(); }
  // What the last step of the engine came to, "" when it failed or none ran.
  [[nodiscard]] const std::string& last_step() const { return last_step_; }

 private:
  struct Step {
    Tool tool;
    std::function<Result<std::string>(const nlohmann::json& in)> run;
  };
  void add(const std::string& name, const std::string& description, const nlohmann::json& properties, const std::vector<std::string>& required,
           std::function<Result<std::string>(const nlohmann::json& in)> run);
  ToolOutcome answer(const ToolCall& c);
  ToolOutcome command(const nlohmann::json& in);
  // The blocks a piece of work may touch: those the call names, inside the ones the human selected.
  [[nodiscard]] Result<std::string> bounded(const std::string& asked) const;
  // The human wrote these words in this conversation, about `what` when they name something that waits (L0, api, C-NNNN); or the reason
  // why they do not count.
  [[nodiscard]] VoidResult quoted(const nlohmann::json& in, const std::string& what = "") const;

  Desk& desk_;
  const TalkOptions& o_;
  std::unique_ptr<IToolHost> files_;
  std::vector<Step> steps_;
  std::string last_step_;
};

}  // namespace kk::agents
