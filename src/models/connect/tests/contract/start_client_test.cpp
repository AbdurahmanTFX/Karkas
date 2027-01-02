// An AI of this computer opened for a person (start_client.hpp, docs/adr/0130).
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/models/start_client.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using Words = std::vector<std::string>;

namespace {

models::DiscoveredClient client(const std::string& id, const std::string& binary) {
  models::DiscoveredClient c;
  c.id = id;
  c.name = id;
  c.binary = binary;
  return c;
}
Words argv(const std::string& id, const models::StartWish& w) { return models::client_start(client(id, "/bin/" + id), w).argv; }

}  // namespace

TEST_CASE("start: an AI opens as an empty chat, with the model and the task where somebody chose them") {
  const models::StartWish bare{.folder = "/p", .model = {}, .effort = {}, .task = {}}, full{.folder = "/p", .model = "m", .effort = "high", .task = "do it"};
  for (const char* id : {"claude", "agy", "codex", "gemini", "qwen", "opencode"}) CHECK_MESSAGE(argv(id, bare) == Words{std::string("/bin/") + id}, id);
  CHECK(argv("claude", full) == Words{"/bin/claude", "--model", "m", "--effort", "high", "do it"});
  CHECK(argv("agy", full) == Words{"/bin/agy", "--model", "m", "--effort", "high", "-i", "do it"});
  CHECK(argv("codex", full) == Words{"/bin/codex", "-m", "m", "-c", "model_reasoning_effort=\"high\"", "do it"});
  CHECK(argv("gemini", full) == Words{"/bin/gemini", "-m", "m", "-i", "do it"});
  CHECK(argv("opencode", full) == Words{"/bin/opencode", "--prompt", "do it"});
  CHECK_FALSE(models::client_start(client("opencode", "/bin/opencode"), full).takes_model);
  auto odd = full;
  odd.effort = "as hard as it can";
  CHECK(argv("claude", odd) == Words{"/bin/claude", "--model", "m", "do it"});
}

TEST_CASE("start: an AI that works by itself may change files and is not asked for more") {
  const models::StartWish w{.folder = "/p", .model = "m", .effort = "high", .task = "do it"}, bare{.folder = "/p", .model = {}, .effort = {}, .task = "do it"};
  const auto work = [](const std::string& id, const models::StartWish& x) { return models::client_work(client(id, "/bin/" + id), x); };
  CHECK(work("claude", w) == Words{"/bin/claude", "-p", "do it", "--permission-mode", "acceptEdits", "--model", "m", "--effort", "high", "--allowedTools", "mcp__karkas"});
  CHECK(work("claude", bare) == Words{"/bin/claude", "-p", "do it", "--permission-mode", "acceptEdits", "--allowedTools", "mcp__karkas"});
  CHECK(work("agy", bare) == Words{"/bin/agy", "-p", "do it", "--mode", "accept-edits"});
  CHECK(work("codex", w) == Words{"/bin/codex", "exec", "--full-auto", "--skip-git-repo-check", "-m", "m", "-c", "model_reasoning_effort=\"high\"", "do it"});
  CHECK(work("opencode", w) == Words{"/bin/opencode", "run", "--model", "m", "do it"});
  CHECK(work("gemini", bare) == Words{"/bin/gemini", "-p", "do it", "--approval-mode", "auto_edit"});
  CHECK(work("cursor", w).empty());  // only with a person in front of it
  CHECK(models::client_work(client("claude", ""), w).empty());
  auto named = bare;
  named.model = "Claude Code";  // what older projects hold in the place of a model
  CHECK(work("claude", named) == work("claude", bare));
}

TEST_CASE("start: a task that begins with a dash is no option") {
  const models::StartWish w{.folder = "/p", .model = {}, .effort = {}, .task = "- rename f\n- add g"};
  for (const char* id : {"claude", "agy", "codex", "gemini", "qwen", "opencode"}) {
    const auto c = client(id, "/bin/" + std::string(id));
    for (const auto& words : {models::client_work(c, w), models::client_start(c, w).argv}) {
      CHECK_MESSAGE(std::ranges::any_of(words, [](const std::string& a) { return !a.starts_with("-") && a.ends_with("- rename f\n- add g"); }), id);
    }
  }
}

TEST_CASE("start: an editor opens the folder in its own window, and the task is left to the person") {
  const auto s = models::client_start(client("cursor", "/bin/cursor"), {.folder = "/p", .model = "m", .effort = {}, .task = "do it"});
  CHECK(s.argv == Words{"/bin/cursor", "/p"});
  CHECK_FALSE(s.terminal);
  CHECK_FALSE(s.takes_task);
  CHECK(models::client_start(client("generic", ""), {}).argv.empty());
}

TEST_CASE("start: where it cannot be started, the command to type is said") {
  base::EditorLookup none;
  none.env = none.find = [](const std::string&) { return std::string(); };
  const auto r = models::start_client(client("claude", "/opt/claude"), {.folder = "/my project", .model = {}, .effort = {}, .task = {}}, none);
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "cd '/my project' && claude"));
  CHECK_FALSE(models::start_client(client("cursor", ""), {.folder = "/p", .model = {}, .effort = {}, .task = {}}, none));
}

#ifndef _WIN32
TEST_CASE("start: a program of an AI is run in the project by the terminal that is here") {
  test::TempDir d{"start"};
  const test::Env shell{"SHELL", "/bin/true"};
  test::write(d / "term", "#!/bin/sh\nshift\nexec \"$@\"\n");
  test::write(d / "claude", "#!/bin/sh\necho \"$(pwd) $*\" > said.tmp\nmv said.tmp said\n");
  for (const char* f : {"term", "claude"}) std::filesystem::permissions(d / f, std::filesystem::perms::owner_all);
  std::filesystem::create_directories(d / "p");
  const auto term = (d / "term").string();
  base::EditorLookup here;
  here.env = [&](const std::string& n) { return n == "TERMINAL" ? term : std::string(); };
  here.find = [&](const std::string& n) { return n == term ? n : std::string(); };
  const auto r = models::start_client(client("claude", (d / "claude").string()), {.folder = d / "p", .model = "opus", .effort = {}, .task = "the block"}, here);
  REQUIRE(r);
  CHECK(r->shown == "cd " + (d / "p").string() + " && claude --model opus 'the block'");
  for (int i = 0; i < 500 && !std::filesystem::exists(d / "p/said"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  CHECK(test::read(d / "p/said") == std::filesystem::canonical(d / "p").string() + " --model opus the block\n");
}
#endif
