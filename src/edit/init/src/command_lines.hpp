#pragma once
// The text of karkas.toml with other commands (builds.cpp). What the person wrote stays beside them as a comment, by the language it was for:
//   # own (cpp): build_command = "./tools/build.sh --fast"
#include <array>
#include <string>
#include <string_view>

#include "kk/base/error.hpp"

namespace kk::edit {

struct Command {
  std::string_view section, key;
};
inline constexpr Command kBuildCommand{"project", "build_command"}, kRunCommand{"project", "run_command"}, kTestCommand{"test", "command"};
inline constexpr std::array<Command, 3> kCommands = {kBuildCommand, kRunCommand, kTestCommand};

// Whose comments they are: the main language, and whether CMake built the program beside them.
struct Owner {
  std::string lang;
  bool by_cmake = false;
};

// The setting stands there once more, as a comment behind the older ones of the same command. Without the setting: as it was.
std::string kept(const std::string& text, const Command& c, const std::string& value, const Owner& owner);

struct Back {
  std::string text;
  bool any = false;       // own commands for this language were there
  bool by_cmake = false;  // and CMake built the program beside them
};
// The last ones the person had for this language, in the place of those that are there now; what has none goes. Without any: as it was.
// `stays`: what stands there is the person's already.
Back own_back(const std::string& text, std::string_view lang, const std::array<bool, 3>& stays);

// What a command waits for that was chosen before its file was there; "" takes the note away.
std::string with_waits(const std::string& text, const Command& c, const std::string& file);
bool waits(const std::string& text, const Command& c);

// A new project waits for the file of its build: nothing is built and tested before.
inline constexpr std::string_view kAwaitsBuild = "# The build and the tests are set as soon as the project has the file of its build.";
bool awaits_build(const std::string& text);
std::string with_awaits(const std::string& text, bool on);

}  // namespace kk::edit
