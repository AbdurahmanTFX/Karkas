#include "kk/base/editor.hpp"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"

namespace kk::base {

namespace {

struct Known {
  std::string_view name;  // the program
  std::string_view args;  // what follows it
  bool terminal = false;  // runs inside a terminal
};

// In the order of preference: windows of their own first, then editors of the terminal.
constexpr std::array kEditors = {
    Known{"code", "-g {file}:{line}"},
    Known{"codium", "-g {file}:{line}"},
    Known{"vscodium", "-g {file}:{line}"},
    Known{"cursor", "-g {file}:{line}"},
    Known{"windsurf", "-g {file}:{line}"},
    Known{"antigravity", "-g {file}:{line}"},
    Known{"zed", "{file}:{line}"},
    Known{"zeditor", "{file}:{line}"},
    Known{"subl", "{file}:{line}"},
    Known{"sublime_text", "{file}:{line}"},
    Known{"kate", "-l {line} {file}"},
    Known{"kwrite", "-l {line} {file}"},
    Known{"gnome-text-editor", "{file}"},
    Known{"gedit", "+{line} {file}"},
    Known{"xed", "+{line} {file}"},
    Known{"pluma", "+{line} {file}"},
    Known{"geany", "-l {line} {file}"},
    Known{"mousepad", "-l {line} {file}"},
    Known{"featherpad", "{file}"},
    Known{"notepad++", "-n{line} {file}"},
    Known{"gvim", "+{line} {file}"},
    Known{"nvim", "+{line} {file}", true},
    Known{"vim", "+{line} {file}", true},
    Known{"hx", "{file}:{line}", true},
    Known{"helix", "{file}:{line}", true},
    Known{"micro", "+{line} {file}", true},
    Known{"kak", "+{line} {file}", true},
    Known{"nano", "+{line} {file}", true},
    Known{"vi", "+{line} {file}", true},
    Known{"emacs", "+{line} {file}"},
    Known{"notepad", "{file}"},
};

// A terminal and what stands between it and the program.
constexpr std::array kTerminals = {
    Known{"kitty", ""},           Known{"foot", ""},   Known{"alacritty", "-e"},       Known{"ghostty", "-e"},
    Known{"wezterm", "start --"}, Known{"konsole", "-e"}, Known{"gnome-terminal", "--"}, Known{"kgx", "--"},
    Known{"xfce4-terminal", "-x"}, Known{"xdg-terminal-exec", ""}, Known{"xterm", "-e"},
};

// Where Windows editors are installed: they are rarely in PATH, and `code` there is a .cmd with a console window.
struct Installed {
  std::string_view variable, path, name;
};
constexpr std::array kInstalled = {
    Installed{"LOCALAPPDATA", "\\Programs\\Microsoft VS Code\\Code.exe", "code"},
    Installed{"ProgramFiles", "\\Microsoft VS Code\\Code.exe", "code"},
    Installed{"LOCALAPPDATA", "\\Programs\\VSCodium\\VSCodium.exe", "codium"},
    Installed{"ProgramFiles", "\\VSCodium\\VSCodium.exe", "codium"},
    Installed{"LOCALAPPDATA", "\\Programs\\cursor\\Cursor.exe", "cursor"},
    Installed{"LOCALAPPDATA", "\\Programs\\Windsurf\\Windsurf.exe", "windsurf"},
    Installed{"LOCALAPPDATA", "\\Programs\\Antigravity\\Antigravity.exe", "antigravity"},
    Installed{"ProgramFiles", "\\Sublime Text\\sublime_text.exe", "sublime_text"},
    Installed{"ProgramFiles", "\\Notepad++\\notepad++.exe", "notepad++"},
    Installed{"ProgramFiles(x86)", "\\Notepad++\\notepad++.exe", "notepad++"},
};

const Known* known(std::string_view name) {
  for (const auto& e : kEditors) {
    if (e.name == name) return &e;
  }
  return nullptr;
}

std::string join_words(std::string_view a, std::string_view b) {
  if (a.empty() || b.empty()) return std::string(a) + std::string(b);
  return std::string(a) + " " + std::string(b);
}

// The name of a program without its folder and extension, in lower case.
std::string base_name(std::string_view program) {
  if (auto cut = program.find_last_of("/\\"); cut != std::string_view::npos) program.remove_prefix(cut + 1);
  auto name = to_lower(program);
  for (std::string_view ext : {".exe", ".cmd", ".bat"}) {
    if (name.ends_with(ext)) name.resize(name.size() - ext.size());
  }
  return name;
}

std::string terminal(const EditorLookup& l) {
  if (auto own = l.env("TERMINAL"); !own.empty() && !l.find(own).empty()) {
    const auto name = base_name(own);
    for (const auto& t : kTerminals) {
      if (t.name == name) return join_words(own, t.args);
    }
    return own + " -e";
  }
  for (const auto& t : kTerminals) {
    if (!l.find(std::string(t.name)).empty()) return join_words(t.name, t.args);
  }
  return {};
}

// `program` as it is written in the command, with the arguments of the editor it is; "" = it needs a terminal and
// there is none. On Windows every console program gets a console of its own.
std::string command_of(std::string_view program, const Known* e, const EditorLookup& l) {
  auto cmd = join_words(program, e != nullptr ? e->args : std::string_view("{file}"));
  if (l.windows || (e != nullptr && !e->terminal)) return cmd;
  const auto term = terminal(l);
  return term.empty() ? std::string() : join_words(term, cmd);
}

}  // namespace

EditorLookup system_editor_lookup() {
  EditorLookup l;
  l.env = [](const std::string& name) {
    const char* v = std::getenv(name.c_str());
    return std::string(v != nullptr ? v : "");
  };
  l.find = [](const std::string& name) {
    auto found = find_in_path(name);
    std::error_code ec;
    return std::filesystem::is_regular_file(found, ec) ? found : std::string();
  };
#ifdef _WIN32
  l.windows = true;
#endif
  return l;
}

std::string editor_command(std::string_view configured, const EditorLookup& l) {
  if (auto own = trim(configured); !own.empty() && own != kOldEditorCommand) return std::string(own);
  for (const char* variable : {"VISUAL", "EDITOR"}) {
    const auto value = l.env(variable);
    const auto words = expand_editor_argv(value, "{file}", 1);  // split as a command; a path may be in quotes
    if (trim(value).empty() || words.empty()) continue;
    const auto& program = words[0];
    const bool path = program.find_first_of("/\\ ") != std::string::npos;
    if (auto cmd = command_of(path ? "\"" + program + "\"" : program, known(base_name(program)), l); !cmd.empty()) return cmd;
  }
  if (l.windows) {
    for (const auto& i : kInstalled) {
      const auto root = l.env(std::string(i.variable));
      if (root.empty()) continue;
      const auto program = root + std::string(i.path);
      if (!l.find(program).empty()) return command_of("\"" + program + "\"", known(i.name), l);
    }
  }
  for (const auto& e : kEditors) {
    if (l.find(std::string(e.name)).empty()) continue;
    if (auto cmd = command_of(e.name, &e, l); !cmd.empty()) return cmd;
  }
  return {};
}

}  // namespace kk::base
