#pragma once
// A program that talks in a terminal, started in a window of its own (docs/adr/0130).
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/editor.hpp"

namespace kk::base {

// The terminal of this computer with the words that stand before a program in it: $TERMINAL, else the first known one; empty: there is none.
std::vector<std::string> terminal_program(const EditorLookup& lookup = system_editor_lookup());

// What starts `argv` in `folder` in that terminal, on Windows in a console. A shell stays open after the program,
// so that its last words can be read. The program does not see that Karkas itself was started by an AI. Empty: no terminal here.
std::vector<std::string> in_terminal(const std::vector<std::string>& argv, const std::filesystem::path& folder, const EditorLookup& lookup = system_editor_lookup());

// What an AI tells the programs it starts, by the names of the variables: another AI that finds it refuses to start, or takes the other's chat for its own.
const std::vector<std::string>& ai_session_variables();

// The same as a person would type it: cd '/a b' && claude "a task".
std::string typed_command(const std::vector<std::string>& argv, const std::filesystem::path& folder);

}  // namespace kk::base
