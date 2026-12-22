#pragma once
// An agent that only answers (docs/adr/0095): what it may know is in its request, its one tool takes the answer. The program
// checks the answer; what is wrong with it goes back to the agent.
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"

namespace kk::agents {

class AnswerToolHost final : public IToolHost {
 public:
  using Check = std::function<std::string(const nlohmann::json& answer)>;  // what is wrong with it, "" when it is taken
  // An answer that is not taken may be given again `repeats` times; the next wrong one ends the run.
  AnswerToolHost(Tool tool, Check check, int repeats = 2);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] bool taken() const { return taken_; }
  [[nodiscard]] const std::string& problem() const { return problem_; }  // of the last answer
  [[nodiscard]] int answers() const { return answers_; }

 private:
  Tool tool_;
  Check check_;
  int repeats_;
  int answers_ = 0;
  bool taken_ = false;
  std::string problem_;
};

}  // namespace kk::agents
