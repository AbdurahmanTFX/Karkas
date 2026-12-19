#pragma once
// What the chat shows of its entries (docs/adr/0071): a conversation of turns — a message, the steps of the
// command it became (folded into one line), the answer — and the parts of an answer a person reads first.
// No window needed; drawn by ui_chat.cpp.
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/chat.hpp"

namespace kk::gui {

// One message and everything up to the next one; indexes into the entries.
struct ChatTurn {
  static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
  std::size_t user = kNone;          // none: entries before the first message
  std::vector<std::size_t> steps;    // progress and log lines
  std::vector<std::size_t> answers;  // results, errors, notices
};
std::vector<ChatTurn> chat_turns(const std::vector<ChatEntry>& entries);

// An answer that is a ticket: its state and the lines of its result, without the KSL around them.
struct ChatAnswer {
  std::string ticket;  // "" = not a ticket: show the text as it is
  std::string status;
  std::string cost;    // "$0.12"; "" = none or zero
  std::vector<std::pair<std::string, std::string>> lines;  // key ("fix", "files", "note", ...) and its text
};
ChatAnswer read_answer(const std::string& text);

// The commands the text itself names as the next step of the protocol ("then: karkas approve L0"), as the
// chat runs them ("/approve L0"); at most three, each once, changes (C-0001) left out: they have buttons.
std::vector<std::string> next_commands(const std::string& text);

}  // namespace kk::gui
