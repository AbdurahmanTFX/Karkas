#pragma once
// The conversation of a project (docs/adr/0019, 0098): what the human wrote in the chat, what the assistant said, what the
// commands did. One JSON object a line in .karkas/chat.jsonl (not in git), added while it goes on, by the window or by
// `karkas talk` in a terminal.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::project {

struct ConversationLine {
  // Said: words of the assistant before its answer; Result: the answer, or what a command printed.
  enum class Kind { User, Progress, Log, Said, Result, Error, Info };
  Kind kind = Kind::Info;
  std::string text;
  std::string mode;    // of User: "talk" | "task" | "bug" | "command" ("idea" | "notes" before ADR 0098); of Said and Result: "talk"
  std::string ticket;  // the ticket the command worked on (when known)
  std::int64_t ts = 0;
  std::string scope;   // of User: what it is about, "block <ids>" | "ticket <id>" | "" = the project
  std::string agent;   // of User: the agent named with /worker, /tester, /architect ("" = none)
  bool operator==(const ConversationLine&) const = default;
};

std::filesystem::path conversation_file(const std::filesystem::path& root);
// The oldest line first; what cannot be read is left out. No file: none.
std::vector<ConversationLine> load_conversation(const std::filesystem::path& root);
// `ts` 0 is now.
VoidResult add_to_conversation(const std::filesystem::path& root, const ConversationLine& line);
void clear_conversation(const std::filesystem::path& root);

}  // namespace kk::project
