#include <doctest/doctest.h>

#include <map>
#include <set>

#include "kk/core/config.hpp"
#include "kk/core/editor.hpp"
#include "kk/core/platform.hpp"

using namespace kk::core;

namespace {

EditorLookup computer(std::set<std::string> programs, std::map<std::string, std::string> env = {}, bool windows = false) {
  EditorLookup l;
  l.env = [env](const std::string& n) { return env.contains(n) ? env.at(n) : std::string(); };
  l.find = [programs](const std::string& n) { return programs.contains(n) ? n : std::string(); };
  l.windows = windows;
  return l;
}

}  // namespace

TEST_CASE("editor: a file never goes to the desktop's choice, which is a browser for code (ADR 0073)") {
  CHECK(editor_command("", computer({"xdg-open", "firefox"})).empty());
  CHECK(editor_command("xdg-open {file}", computer({"xdg-open", "firefox"})).empty());
  CHECK(editor_command("xdg-open {file}", computer({"xdg-open", "kate"})) == "kate -l {line} {file}");
}

TEST_CASE("editor: the configured one first, then VISUAL and EDITOR, then what is found") {
  const std::set<std::string> all{"code", "nvim", "kitty", "kate"};
  CHECK(editor_command("subl {file}:{line}", computer(all)) == "subl {file}:{line}");
  CHECK(editor_command("", computer(all, {{"VISUAL", "kate"}, {"EDITOR", "nvim"}})) == "kate -l {line} {file}");
  CHECK(editor_command("", computer(all, {{"EDITOR", "/usr/bin/nvim"}})) == "kitty \"/usr/bin/nvim\" +{line} {file}");
  CHECK(editor_command("", computer(all, {{"EDITOR", "code --wait"}})) == "code -g {file}:{line}");
  CHECK(editor_command("", computer(all)) == "code -g {file}:{line}");
}

TEST_CASE("editor: one that runs in a terminal gets a terminal, or it is not started") {
  CHECK(editor_command("", computer({"nvim", "kitty"})) == "kitty nvim +{line} {file}");
  CHECK(editor_command("", computer({"vim", "konsole"})) == "konsole -e vim +{line} {file}");
  CHECK(editor_command("", computer({"nvim", "kitty", "foot"}, {{"TERMINAL", "foot"}})) == "foot nvim +{line} {file}");
  CHECK(editor_command("", computer({"nvim"})).empty());
  // an editor nobody here knows may need a terminal
  CHECK(editor_command("", computer({"kitty"}, {{"EDITOR", "ed"}})) == "kitty ed {file}");
}

TEST_CASE("editor: Windows looks where editors are installed, and Notepad is always there") {
  const std::map<std::string, std::string> env{{"LOCALAPPDATA", "C:\\Users\\ann\\AppData\\Local"}, {"ProgramFiles", "C:\\Program Files"}};
  const std::string code = "C:\\Users\\ann\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe";
  CHECK(editor_command("", computer({code, "notepad"}, env, true)) == "\"" + code + "\" -g {file}:{line}");
  const std::string npp = "C:\\Program Files\\Notepad++\\notepad++.exe";
  CHECK(editor_command("xdg-open {file}", computer({npp, "notepad"}, env, true)) == "\"" + npp + "\" -n{line} {file}");
  CHECK(editor_command("", computer({"notepad"}, env, true)) == "notepad {file}");
  auto argv = expand_editor_argv(editor_command("", computer({code}, env, true)), "C:\\my project\\a b.cpp", 7);
  REQUIRE(argv.size() == 3);
  CHECK(argv[0] == code);
  CHECK(argv[2] == "C:\\my project\\a b.cpp:7");
}

TEST_CASE("editor: the old default of karkas.toml does not hide the editor of the user's own file") {
  Config cfg;
  CHECK(cfg.editor_command.empty());
  REQUIRE(apply_config_text(cfg, "[gui]\neditor_command = \"nano {file}\"\n", "config.toml"));  // the user's own
  REQUIRE(apply_config_text(cfg, "[gui]\neditor_command = \"xdg-open {file}\"\n", "karkas.toml"));
  CHECK(cfg.editor_command == "nano {file}");
  REQUIRE(apply_config_text(cfg, "[gui]\neditor_command = \"kate {file}\"\n", "karkas.toml"));
  CHECK(cfg.editor_command == "kate {file}");
}
