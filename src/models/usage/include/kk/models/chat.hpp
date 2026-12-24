#pragma once
// The main chat: what a session of Claude Code costs (docs/adr/0088). Each step sends the whole chat again, so the size of
// the chat counts with every step. Read from the session's own log (~/.claude/projects/<project>/<session>.jsonl), which
// stays where it is; nothing is sent anywhere.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

struct ChatUsage {
  std::filesystem::path file;
  std::string model;          // of the last step
  int steps = 0;              // calls of the model
  Tokens tokens;              // of all steps
  std::int64_t size = 0;      // the chat as the last step sent it
  std::int64_t first = 0;     // as the first step sent it: what a new chat starts with
  std::int64_t size_before = 0;  // when the user wrote last
  std::int64_t at = 0;        // unix time the log was written last
  [[nodiscard]] std::int64_t mean() const;  // tokens sent per step
};
Result<ChatUsage> chat_usage(const std::filesystem::path& transcript);

// The folder of a project's sessions; `claude_home` is CLAUDE_CONFIG_DIR or ~/.claude when empty.
std::filesystem::path chats_dir(const std::filesystem::path& root, const std::filesystem::path& claude_home = {});
// The chats of a project, the newest first, at most `max`.
std::vector<ChatUsage> project_chats(const std::filesystem::path& root, const std::filesystem::path& claude_home = {}, std::size_t max = 10);

// "35 steps, 148K tokens a step, now 263K; 4.9M read from the cache, 260K written, 74K output, $5.10"; no money without a price.
std::string chat_line(const project::Config& cfg, const ChatUsage& u);
// What the Stop hook tells the user: the chat reached [limits] chat_tokens, or grew by half of it again, since the user wrote
// last; "" otherwise.
std::string chat_hint(const project::Config& cfg, const ChatUsage& u);
// What the hook before a Read answers the model: a whole code file of the project over [limits] read_bytes is read in pieces.
// "" = the read may go on (a part, a small file, no code, outside the project).
std::string read_hint(const project::Config& cfg, const std::filesystem::path& root, const std::filesystem::path& file, bool part);

}  // namespace kk::models
