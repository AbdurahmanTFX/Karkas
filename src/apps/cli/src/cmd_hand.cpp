// karkas hand <block> "<task>": the AI the user gave the block to does the task, in a run of its own (docs/adr/0131). Whoever talks with the user
// calls it, and reads at its end what was done and which files changed.
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>

#include "app.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/terminal.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/start_client.hpp"
#include "kk/project/block_ai.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::cli {

namespace {

constexpr const char* kHanded = "KARKAS_HANDED";  // in the environment of an AI that got a block: it does the work itself

fs::path hand_lock(const fs::path& root) { return root / ".karkas" / "hand.lock"; }

std::string named(const project::BlockAi& ai) {
  const auto name = models::mcp_client_name(ai.client);
  return name + (ai.model.empty() || ai.model == name ? "" : ", model " + ai.model);
}

std::string order(const std::string& block, const std::string& task) {
  return fmt::format(
      "This is work on the block {1} of a Karkas project. What has to be done:\n{0}\n\nkk_view {1} shows its card with what it may rely on, kk_code its functions, kk_pins what its people want. "
      "Change only the files of this block and of its tests. What needs another block or another card you do not change: say it at the end. Do it to the end without asking, "
      "nobody is there to answer. Then kk_check and kk_run_tests for {1}, and say in a few lines what you changed and what is left.",
      base::trim(task), block);
}

std::string files(const edit::Changed& c) {
  std::string out;
  for (const auto& [word, list] : {std::pair("new", &c.added), std::pair("changed", &c.edited), std::pair("gone", &c.removed)}) {
    for (const auto& f : *list) out += fmt::format("  {:<8} {}\n", word, f);
  }
  return out.empty() ? std::string("  no file changed\n") : out;
}

AutoRegister reg([](CLI::App& cli, App& app) {
  static std::string block, task;
  static bool show = false;
  auto* cmd = cli.add_subcommand("hand", "the AI you gave a block to does a task in it, by itself ([blocks] of karkas.toml, or the window)");
  cmd->add_option("block", block, "the block")->required();
  cmd->add_option("task", task, "what has to be done, with everything it needs to know")->required();
  cmd->add_flag("--show", show, "only say what would be started");
  cmd->callback([&app] {
    const auto root = app.root();
    setup_logging(app, root, false);
    if (std::getenv(kHanded) != nullptr) die("this AI was started for a block itself: it does the work, it hands nothing on");
    const auto cfg = project::load_config(root);
    if (!cfg) die(cfg.error().str());
    const auto schema = project::load_schema(root);
    if (!schema) die(schema.error().str());
    if (schema->find(block) == nullptr) die("there is no block " + block);
    if (base::trim(task).empty()) die("say what has to be done");
    const auto ai = project::block_ai(*cfg, block);
    if (!ai) die(block + " has no AI of its own: do the work yourself. The user gives it one in the window, or with [blocks] in karkas.toml: " + block + " = \"claude:sonnet\"");
    models::DiscoverOptions look;
    look.project_root = root;
    const auto clients = models::discover_clients(look);
    const auto c = std::ranges::find(clients, ai->client, &models::DiscoveredClient::id);
    if (c == clients.end()) die("no AI \"" + ai->client + "\" is known (karkas ai lists them)");
    if (!c->connected) die(fmt::format("{} is not connected to this project: karkas ai connect {}", c->name, ai->client));
    auto argv = models::client_work(*c, {.folder = root, .model = ai->model, .effort = ai->effort, .task = order(block, task)});
    if (c->binary.empty()) die(fmt::format("{} is connected, but its program was not found on this computer. Tell the user: the block {} is its", c->name, block));
    if (argv.empty()) die(fmt::format("{} works only with somebody in front of it. Ask the user to open it: the block {} is its", c->name, block));
    if (show) {
      for (const auto& a : argv) std::cout << a << "\n";
      return;
    }
    // The way back is that of the whole project: two at once would take the work of each other with it.
    const base::FileLock alone(hand_lock(root), [] { die("another AI works on a block right now: hand the work out one after the other, this one when that is done"); });
    const auto before = edit::take_snapshot(root, fmt::format("before {} works on {}", c->name, block), "hand");
    if (!before) die("the project could not be kept before the work: " + before.error().message);
    std::cerr << named(*ai) << " works on " << block << "\n";
    stop_gently();
    base::RunOptions o;
    const auto beside = fs::path(argv.front()).parent_path().string();
#ifdef __linux__
    // Whoever kills Karkas cannot be answered: the AI would go on unseen, on the account of the user.
    if (const auto tie = base::find_in_path("setpriv"); !tie.empty()) {
      base::RunOptions probe;
      probe.argv = {tie, "--pdeathsig", "TERM", "--", "true"};
      if (const auto r = base::run(probe); r && r->ok()) argv.insert(argv.begin(), {tie, "--pdeathsig", "TERM", "--"});
    }
#endif
    o.argv = argv;
    o.cwd = root;
    // Its own login pays, not a key of the environment; a program of npm finds its node beside itself; it is in this folder, whatever started Karkas
    // says; and the tests of a block may take their time (docs/adr/0076, 0084).
    const char* path = std::getenv("PATH");
    o.env = {{kHanded, block}, {"PWD", root.string()}, {"MCP_TIMEOUT", "300000"}, {"MCP_TOOL_TIMEOUT", "900000"}};
    o.env["PATH"] = beside + (path == nullptr ? std::string() : std::string(1, base::path_list_separator()) + path);
    o.timeout = std::chrono::hours(3);
    o.clean_env = false;  // it is the user's own AI, signed in as they are
    o.unset_env = {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN", "OLDPWD", "Path"};
    o.unset_env.insert(o.unset_env.end(), base::ai_session_variables().begin(), base::ai_session_variables().end());
    o.stop = [] { return base::cancel_requested(); };
    o.on_output = [](std::string_view piece) { std::cout << piece << std::flush; };
    const auto r = base::run(o);
    if (!r) die(c->name + " did not start: " + r.error().message);
    const auto changed = edit::changed_since(root, before->id);
    std::cout << fmt::format("\n{} on {}: {}\n{}back to how it was: karkas undo {}\n", named(*ai), block, r->stopped ? "stopped" : r->ok() ? "done" : fmt::format("ended with code {}", r->exit_code),
                             changed ? files(*changed) : changed.error().message + "\n", before->id);
    if (!r->ok()) std::exit(1);
  });
});

}  // namespace

bool is_handed() { return std::getenv(kHanded) != nullptr; }

// Codex gives the servers it starts nothing of its environment.
bool is_handed(const fs::path& root) { return is_handed() || base::lock_held(hand_lock(root)); }

std::string block_ai_text(const fs::path& root, const std::string& block) {
  const auto cfg = project::load_config(root);
  const auto ai = cfg && cfg->tool() ? project::block_ai(*cfg, block) : std::nullopt;
  if (!ai) return {};
  if (is_handed()) return {};  // it is the one
  return fmt::format(
      "\nITS AI: the user gave {} to {}. If that is you, work on it. The same AI with another model: give the work to a subagent with that model. Another AI: design here, and have it write "
      "the code: karkas hand {} \"<the task, with what it needs to know>\" (one at a time, it takes minutes; its answer and the changed files come back), then check what it did.\n",
      ai->block == block ? "this block" : "this block with all of " + ai->block, named(*ai), block);
}

}  // namespace kk::cli
