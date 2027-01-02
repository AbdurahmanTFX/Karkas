#pragma once
// What is known of the chats that work on a project, beside its snapshots, and what a chat did by its own account: the file its client
// writes it down in (Claude Code). So a chat answers for its own changes, not for those of another chat or of the person.
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace kk::build {

struct Chat {
  std::string since;       // the snapshot of the last message
  std::int64_t at = 0;     // when it came
  std::string began;       // the snapshot its work began with: of the first message since nothing of it was left open; "" = nothing is
  std::int64_t began_at = 0;
  int held = 0;            // how often it was kept at work since the message
  std::string transcript;  // the file its client writes it down in
};

std::optional<Chat> load_chat(const std::filesystem::path& root, const std::string& id);
void save_chat(const std::filesystem::path& root, const std::string& id, const Chat& c);
// All of them but `except`, by a name of their own; those nobody wrote in for two weeks are taken away.
std::map<std::string, Chat> other_chats(const std::filesystem::path& root, const std::string& except);

struct Acts {
  bool known = false;           // there is such a file; without one nobody knows what the chat did
  std::set<std::string> files;  // written by it, from the root of the project
  bool may = false;             // it did something that may have written others: a command, a subagent
  bool asks = false;            // it stopped with a question (kk_done(ask))
};
Acts acts_of(const std::string& transcript, const std::filesystem::path& root, std::int64_t since);

// Whether a command of the shell can only look: grep, ls, git log and the like, writing nowhere.
bool only_looks(std::string_view command);

}  // namespace kk::build
