#include "kk/agents/answer_tools.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

AnswerToolHost::AnswerToolHost(Tool tool, Check check, int repeats) : tool_(std::move(tool)), check_(std::move(check)), repeats_(repeats) {}

std::vector<Tool> AnswerToolHost::tools() const { return {tool_}; }

ToolOutcome AnswerToolHost::call(const ToolCall& c) {
  if (c.name != tool_.name) return err(fmt::format("there is no tool {}: everything you need is in your request, answer with {}", c.name, tool_.name));
  if (taken_) return done("it was taken already");
  ++answers_;
  bool bad = false;
  const auto in = parse_input(c, bad);
  problem_ = bad ? "the answer is no JSON object" : check_(in);
  if (problem_.empty()) {
    taken_ = true;
    return done("taken");
  }
  if (answers_ > repeats_) return {"not taken: " + problem_, true, true, {}};
  return err(fmt::format("not taken:\n{}\nSend the whole answer again with {}, corrected.", problem_, tool_.name));
}

}  // namespace kk::agents
