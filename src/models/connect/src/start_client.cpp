#include "kk/models/start_client.hpp"

#include <algorithm>

#include "kk/base/platform.hpp"
#include "kk/base/terminal.hpp"
#include "kk/models/clients.hpp"

namespace kk::models {

namespace {

// What the command line of the client takes: no name of an AI in the place of a model, as older projects hold it, and no level it does not know.
StartWish fitting(const DiscoveredClient& client, StartWish wish) {
  if (wish.model == client.name || wish.model == mcp_client_name(client.id)) wish.model.clear();
  const auto levels = client_effort_levels(client.id);
  if (std::ranges::find(levels, wish.effort) == levels.end()) wish.effort.clear();
  if (wish.task.starts_with("-")) wish.task = "The task:\n" + wish.task;  // a list, which the program would take for an option
  return wish;
}

}  // namespace

ClientStart client_start(const DiscoveredClient& client, const StartWish& asked) {
  ClientStart out;
  const auto wish = fitting(client, asked);
  if (client.binary.empty()) return out;
  const auto& id = client.id;
  const auto add = [&](std::initializer_list<std::string> words) { out.argv.insert(out.argv.end(), words); };
  out.argv = {client.binary};
  const bool thinks = !wish.effort.empty();
  if (id == "claude" || id == "agy") {
    if (!wish.model.empty()) add({"--model", wish.model});
    if (thinks) add({"--effort", wish.effort});
    if (!wish.task.empty() && id == "agy") add({"-i"});
    if (!wish.task.empty()) add({wish.task});
  } else if (id == "codex") {
    if (!wish.model.empty()) add({"-m", wish.model});
    if (thinks) add({"-c", "model_reasoning_effort=\"" + wish.effort + "\""});
    if (!wish.task.empty()) add({wish.task});
  } else if (id == "gemini" || id == "qwen") {
    if (!wish.model.empty()) add({"-m", wish.model});
    if (!wish.task.empty()) add({"-i", wish.task});
  } else if (id == "opencode") {
    out.takes_model = false;  // only its `run` has the option
    if (!wish.task.empty()) add({"--prompt", wish.task});
  } else if (id == "goose") {
    add({"session"});
    out.takes_task = out.takes_model = false;
  } else if (id == "cursor" || id == "windsurf" || id == "vscode") {
    add({wish.folder.string()});
    out.terminal = out.takes_task = out.takes_model = false;
  } else {
    out.takes_task = out.takes_model = false;
  }
  return out;
}

std::vector<std::string> client_work(const DiscoveredClient& client, const StartWish& asked) {
  const auto wish = fitting(client, asked);
  const auto& id = client.id;
  if (client.binary.empty()) return {};
  std::vector<std::string> out = {client.binary};
  const auto add = [&](std::initializer_list<std::string> words) { out.insert(out.end(), words); };
  const auto with = [&](const char* option, const std::string& value) {
    if (!value.empty()) add({option, value});
  };
  // Each may change files of the folder without asking, and nothing else it would ask for.
  if (id == "claude") {
    add({"-p", wish.task, "--permission-mode", "acceptEdits"});
    with("--model", wish.model);
    with("--effort", wish.effort);
    add({"--allowedTools", "mcp__karkas"});
  } else if (id == "agy") {
    add({"-p", wish.task, "--mode", "accept-edits"});
    with("--model", wish.model);
    with("--effort", wish.effort);
  } else if (id == "codex") {
    add({"exec", "--full-auto", "--skip-git-repo-check"});
    with("-m", wish.model);
    if (!wish.effort.empty()) add({"-c", "model_reasoning_effort=\"" + wish.effort + "\""});
    add({wish.task});
  } else if (id == "opencode") {
    add({"run"});
    with("--model", wish.model);
    add({wish.task});
  } else if (id == "gemini" || id == "qwen") {
    add({"-p", wish.task, "--approval-mode", "auto_edit"});
    with("-m", wish.model);
  } else {
    return {};
  }
  return out;
}

Result<Started> start_client(const DiscoveredClient& client, const StartWish& wish, const base::EditorLookup& lookup) {
  const auto start = client_start(client, wish);
  if (start.argv.empty()) return fail("start", client.name + " has no program that Karkas could start here: open it yourself in " + wish.folder.string());
  const auto shown = base::typed_command(start.argv, wish.folder);
  const auto argv = start.terminal ? base::in_terminal(start.argv, wish.folder, lookup) : start.argv;
  if (argv.empty()) return fail("start", "no terminal was found here (the variable TERMINAL names one). Type it yourself: " + shown);
  if (!base::spawn_detached(argv)) return fail("start", argv.front() + " did not start. Type it yourself: " + shown);
  return Started{.shown = shown, .takes_task = start.takes_task, .takes_model = start.takes_model};
}

}  // namespace kk::models
