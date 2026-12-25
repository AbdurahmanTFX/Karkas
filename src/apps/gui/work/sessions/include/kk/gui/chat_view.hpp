#pragma once
// What the chat shows of its entries (docs/adr/0071): a conversation of turns — a message, the steps of the
// command it became (folded into one line), the answer — and the parts of an answer a person reads first.
// No window needed; drawn by chat_panel.cpp.
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/chat.hpp"

namespace kk::gui {

// One message and everything up to the next one; indexes into the entries.
struct ChatTurn {
  static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
  std::size_t user = kNone;  // none: entries before the first message
  // Progress and log lines, folded into one line, up to the next words of the assistant (docs/adr/0098).
  struct Part {
    std::vector<std::size_t> steps;
    std::size_t said = kNone;  // the words that end them; none: the steps before the answer
  };
  std::vector<Part> parts;
  std::vector<std::size_t> answers;  // results, errors, notices
  std::size_t spent = kNone;         // the last line of the assistant's run: which AI, how many steps, what it cost
};
std::vector<ChatTurn> chat_turns(const std::vector<ChatEntry>& entries);

// What the work of a turn leaves for the human, as the program says it between its steps: whatever the words of the assistant's answer
// are, the chat has the buttons for it (docs/adr/0098).
struct ChatLeft {
  std::vector<std::string> tickets;  // it worked on
  std::vector<std::string> changes;  // that wait for a yes
  std::vector<std::string> next;     // steps of the protocol, as next_commands gives them
  std::vector<std::string> proposals;  // of the notes assistant (docs/adr/0039)
  std::string spent;                 // which AI answered and what it cost: "deepseek-chat · $0.0021"
};
ChatLeft left_by(const std::vector<ChatEntry>& entries, const ChatTurn& turn);

// The file of the project a link of an answer leads to, from the root, and its line (0: none is named): "src/a.cpp:12", "src/a.cpp#L12".
// Nothing for a web address and for what lies outside of the project.
std::optional<std::pair<std::string, int>> project_file(const std::filesystem::path& root, const std::string& href);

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
