#pragma once
// The end of a turn of the AI (docs/adr/0123): the hooks of the client keep it at work until what it changed was checked (kk_done). A message
// of the user begins a new count; after two times the user is told instead. Nothing is built here and no model is asked.
#include <filesystem>
#include <string>
#include <string_view>

#include "kk/project/config.hpp"

namespace kk::build {

struct HoldInput {
  bool tool = false;     // [agents] mode = "tool"
  bool changed = false;  // files of the program or cards, since the last message of the user in this chat
  bool passed = false;   // the last check found nothing missing, and the project is what it looked at
  bool asked = false;    // the AI stops with a question it noted (kk_done(ask))
  int held = 0;          // how often it was kept since the message
};
enum class Hold { Go, Keep, Tell };
inline constexpr int kMostHeld = 2;
Hold hold(const HoldInput& in);

// `input` is what Claude Code gives its hooks on the standard input. What cannot be read stands in nobody's way.
// UserPromptSubmit: takes the snapshot. The JSON to answer with when that failed, "" = nothing to say.
std::string message_came(const std::filesystem::path& root, std::string_view input);
// Stop: the JSON to answer with, "" = the turn may end.
std::string turn_ends(const std::filesystem::path& root, const project::Config& cfg, std::string_view input);

}  // namespace kk::build
