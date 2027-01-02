// A program in a terminal window of its own (terminal.hpp, docs/adr/0130).
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <thread>

#include "kk/base/platform.hpp"
#include "kk/base/terminal.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using Words = std::vector<std::string>;

namespace {

base::EditorLookup computer(std::set<std::string> programs, std::map<std::string, std::string> env = {}, bool windows = false) {
  base::EditorLookup l;
  l.env = [env](const std::string& n) { return env.contains(n) ? env.at(n) : std::string(); };
  l.find = [programs](const std::string& n) { return programs.contains(n) ? n : std::string(); };
  l.windows = windows;
  return l;
}

Words first(const Words& all, std::size_t n) { return {all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(n, all.size()))}; }

}  // namespace

TEST_CASE("terminal: the one that is chosen, else the first that is here, each with the word it wants before the program") {
  CHECK(first(base::in_terminal({"claude"}, "/p", computer({"kitty", "foot"})), 2) == Words{"kitty", "/bin/sh"});
  CHECK(first(base::in_terminal({"claude"}, "/p", computer({"kitty", "foot"}, {{"TERMINAL", "foot"}})), 2) == Words{"foot", "/bin/sh"});
  CHECK(first(base::in_terminal({"claude"}, "/p", computer({"wezterm"})), 4) == Words{"wezterm", "start", "--", "/bin/sh"});
  CHECK(first(base::in_terminal({"claude"}, "/p", computer({"/my own/term"}, {{"TERMINAL", "/my own/term"}})), 2) == Words{"/my own/term", "-e"});
  CHECK(base::in_terminal({"claude"}, "/p", computer({})).empty());
  CHECK(base::in_terminal({}, "/p", computer({"kitty"})).empty());
}

TEST_CASE("terminal: on Windows a console of its own, with words that cannot become a command") {
  const auto argv = base::in_terminal({"C:\\ai\\claude.cmd", "work on \"a & b\"\n%PATH%"}, "C:\\my project", computer({}, {}, true));
  REQUIRE(argv.size() == 5);
  CHECK(argv[0] == "cmd.exe");
  CHECK(argv[4] == "start \"\" /D \"C:\\my project\" \"C:\\ai\\claude.cmd\" \"work on 'a  b'  PATH \"");
}

TEST_CASE("terminal: what a person would type") {
  CHECK(base::typed_command({"/usr/bin/claude", "a task's end"}, "/home/a b/p") == "cd '/home/a b/p' && claude 'a task'\\''s end'");
  CHECK(base::typed_command({"opencode"}, "/p") == "cd /p && opencode");
}

#ifndef _WIN32
TEST_CASE("terminal: the program runs in the folder, gets its words whole and does not see whose child Karkas is") {
  test::TempDir d{"terminal"};
  const test::Env inside{"CLAUDECODE", "1"}, shell{"SHELL", "/bin/true"};
  // A terminal nobody knows: -e, then what it runs.
  test::write(d / "term", "#!/bin/sh\nshift\nexec \"$@\"\n");
  test::write(d / "my ai", "#!/bin/sh\nprintf '%s|%s|%s' \"$(pwd)\" \"$1\" \"${CLAUDECODE-none}\" > said.tmp\nmv said.tmp said\n");
  for (const char* f : {"term", "my ai"}) std::filesystem::permissions(d / f, std::filesystem::perms::owner_all);
  std::filesystem::create_directories(d / "the project");
  const auto term = (d / "term").string();
  const auto argv = base::in_terminal({(d / "my ai").string(), "a $(task) \"of\"\ntwo lines"}, d / "the project", computer({term}, {{"TERMINAL", term}}));
  REQUIRE(base::spawn_detached(argv));
  for (int i = 0; i < 500 && !std::filesystem::exists(d / "the project/said"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  CHECK(test::read(d / "the project/said") == std::filesystem::canonical(d / "the project").string() + "|a $(task) \"of\"\ntwo lines|none");
}
#endif
