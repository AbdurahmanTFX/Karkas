#pragma once
// The command line of karkas-gui (14): what opens, and the headless checks and recorded demos (ADR 0074).
#include <optional>
#include <string>
#include <vector>

namespace kk::gui {

struct Options {
  std::string project, scope, select, lang, layout_file;
  std::vector<std::string> beside;  // more projects, each in a tab of its own
  int win_w = 1600;
  int win_h = 950;
  float block_scale = 0;
  bool all_levels = false;
  bool open_settings = false;
  bool open_project_settings = false;
  bool open_chat = false;
  bool open_proto = false;
  bool version = false;
  // Headless checks: scripted input (script.hpp), the frames before it, the picture after it.
  std::string script_text;
  int frames = 0;
  std::string screenshot;
  bool show = false;       // the check's window shown, the scripted pointer drawn (a recorded demo)
  int max_seconds = 30;    // a check ends after this at the latest
  float forced_scale = 0;  // a check's own display scale, so its picture is the same on every screen (ADR 0074)
  std::string record;      // raw RGB frames of the script: a file, or "-" for stdout (a recorded demo)
};

// The arguments after the program's name; nullopt at one it does not know. --version ends the reading.
std::optional<Options> parse_options(const std::vector<std::string>& args);

// The usage text, for stderr.
const char* usage_text();

}  // namespace kk::gui
