#pragma once
// The assistant of the chat (docs/adr/0098): it answers the human in words, looks things up in the project, and hands work to the
// steps of the engine. Whether a message is talk or a request is the model's to see, no word of it is looked at here.
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/project/conversation.hpp"

namespace kk::agents {

struct Desk;

struct TalkOptions {
  std::string message;
  std::string scope;   // the blocks the human selected, separated by commas: work stays inside them (docs/adr/0034)
  std::string ticket;  // the ticket the human writes about
  std::string approve;  // what a button approves together with the message (L0, api, C-NNNN): done before the assistant reads it
  std::vector<project::ConversationLine> before;  // the conversation before this message
  // What the application lends: tools of its own, and the commands of the chat that are no step of the engine.
  std::vector<Tool> tools;
  std::function<ToolOutcome(const ToolCall&)> use;
  std::function<ToolOutcome(const std::vector<std::string>& args)> command;
  std::function<void(const std::string&)> said;  // words of the assistant before its answer, as they come
};

// The answer to the message, when everything the assistant started for it is done.
Result<std::string> talk(Desk& desk, const TalkOptions& options);

// The conversation as the turns of a model: what was talked, and what the program did as notes on the human's side. The end of a
// long one: the last whole chapter of so many bytes and the one that is being written, so that its beginning stays where it
// is from message to message (the caches of the APIs keep the beginning of a request).
std::vector<Said> history_of(const std::vector<project::ConversationLine>& lines, std::size_t chapter);

}  // namespace kk::agents
