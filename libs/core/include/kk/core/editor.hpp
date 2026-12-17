#pragma once
// The text editor a file is opened in outside Karkas (docs/adr/0073).

#include <functional>
#include <string>
#include <string_view>

namespace kk::core {

// What the choice depends on, so that tests choose on any computer.
struct EditorLookup {
  std::function<std::string(const std::string&)> env;                // a variable of the environment, "" = not set
  std::function<std::string(const std::string&)> find;               // a program by name or full path, "" = not here
  bool windows = false;
};
EditorLookup system_editor_lookup();

// The command template for expand_editor_argv ("kitty nvim +{line} {file}"): the configured one, else $VISUAL and
// $EDITOR, else the first known editor found, one that runs in a terminal together with a terminal. Never the
// desktop's choice for the file: it has none for most code and gives such files to a browser. "" = no editor here.
std::string editor_command(std::string_view configured, const EditorLookup& lookup = system_editor_lookup());

// The value every karkas.toml had before ADR 0073. It means "not chosen".
inline constexpr std::string_view kOldEditorCommand = "xdg-open {file}";

}  // namespace kk::core
