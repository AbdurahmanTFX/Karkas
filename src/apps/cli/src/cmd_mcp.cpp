// karkas mcp — MCP server over stdio (15). stdout carries protocol messages only.
#include <fmt/format.h>
#include <spdlog/spdlog.h>
#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "app.hpp"
#include "project_tools.hpp"
#include "kk/agents/brief.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/agents/router.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/mcp/server.hpp"
#include "kk/models/chat.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/mcp_turns.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/shop/taking.hpp"

#ifdef _WIN32
#include "kk/base/win_process.hpp"
#else
extern char** environ;
#endif

namespace kk::cli {

namespace {

// The engine of a ticket, started in the background by kk_task / kk_debug / kk_ticket_run: the
// same `karkas ticket run` the GUI and a terminal use (ADR 0024). Its output goes to a log file —
// never to this server's stdout, which carries the protocol.
#ifdef _WIN32
using EngineProcess = std::shared_ptr<base::win::Child>;  // docs/adr/0046
#else
using EngineProcess = pid_t;
#endif
struct Started {
  EngineProcess pid{};
  std::string log;
  bool done = false;
  int exit_code = 0;
  bool reported = false;  // its result was shown once (ended_ticket_text)
};

Result<EngineProcess> spawn_engine(const fs::path& root, const std::vector<std::string>& args, const fs::path& log) {
  std::error_code ec;
  fs::create_directories(log.parent_path(), ec);
  std::string exe = base::self_executable().string();  // also after a rebuild (bugs.txt 9)
  if (exe.empty()) return kk::fail("mcp", "cannot find the karkas executable");
  std::vector<std::string> argv_s = {exe, "--project", root.string()};
  argv_s.insert(argv_s.end(), args.begin(), args.end());
#ifdef _WIN32
  // Not in a job of this server: a stop of the client does not end it (as its own session on Linux).
  base::win::SpawnSpec sp;
  sp.argv = argv_s;
  sp.out = base::win::SpawnSpec::Io::File;
  sp.out_file = log;
  sp.err = base::win::SpawnSpec::Io::ToStdout;
  sp.own_job = false;
  auto child = base::win::Child::spawn(sp);
  if (!child) return kk::fail("mcp", "cannot start karkas: " + child.error().message);
  return std::make_shared<base::win::Child>(std::move(*child));
#else
  std::vector<char*> argv;
  for (auto& a : argv_s) argv.push_back(a.data());
  argv.push_back(nullptr);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 1, log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  posix_spawn_file_actions_adddup2(&fa, 1, 2);
  posix_spawnattr_t at;
  posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID);  // its own session: a stop of the client does not kill it
  pid_t pid = 0;
  int rc = posix_spawn(&pid, exe.c_str(), &fa, &at, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&at);
  if (rc != 0) return kk::fail("mcp", fmt::format("cannot start karkas: {}", std::strerror(rc)));
  return pid;
#endif
}

// The MCP tiers the maps of mode api use ([roles], [levels], [blocks]): their runs wait for an MCP client even
// though the other agents go through the API (ADR 0055), each named with the client it is bound to (ADR 0056).
std::vector<std::string> mcp_tiers_used(const project::Config& cfg) {
  std::set<std::string> out;
  auto add = [&](const std::string& name) {
    const auto* t = cfg.tier(name);
    if (t == nullptr || !t->is_mcp()) return;
    auto client = t->bound_client();
    out.insert(client.empty() ? name : fmt::format("{} for {}", name, models::mcp_client_name(client)));
  };
  for (const auto& [_, t] : cfg.roles) add(t);
  for (const auto& [_, t] : cfg.levels) add(t);
  for (const auto& [_, t] : cfg.block_tiers) add(t);
  return {out.begin(), out.end()};
}

// Mode api with MCP tiers in use: the sentence that tells the client that some runs wait for it ("" otherwise).
std::string mixed_note(const fs::path& root) {
  auto cfg = project::load_config(root);
  if (!cfg || cfg->mcp()) return {};
  auto used = mcp_tiers_used(*cfg);
  if (used.empty()) return {};
  return fmt::format(" Karkas's own agents call their APIs, except on the levels and blocks with MCP tiers ({}): those runs wait "
                     "for an MCP client; kk_agent_next(list=true, wait_s=300) names each, serve the ones meant for you with "
                     "kk_agent_next / kk_agent_act.",
                     base::join(used, ", "));
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("mcp", "MCP server over stdio for external AI clients (Antigravity, Cursor, VS Code, Codex, Gemini CLI, Claude Code...)");
  static bool only_agent = false;
  static std::string client_id;
  static std::vector<std::string> only_tools;
  cmd->add_option("--tools", only_tools, "only these tools: an agent that may ask what the blocks guarantee and see nothing else (karkas trial, ADR 0095)")->delimiter(',');
  cmd->add_flag("--only-agent", only_agent,
                "only kk_agent_next and kk_agent_act: the server of a headless session Karkas starts for one run (ADR 0029, ADR 0055)");
  cmd->add_option("--client", client_id,
                  "the MCP client this server serves (claude, agy, cursor, ...): it takes only the agent turns meant for it "
                  "(tiers with client = <id>) or for any client; default: from the client's initialize (ADR 0056)");
  cmd->callback([&app] {
    // A headless session Karkas started for a run says whose turns it serves: the config of its client may name another
    // project (ADR 0090).
    if (const char* project = std::getenv(models::kServeProject); project != nullptr && *project != '\0') {
      app.project_opt = project;
      only_agent = true;
      if (const char* client = std::getenv(models::kServeClient); client != nullptr && *client != '\0') client_id = client;
    }
    auto root = app.root();
    setup_logging(app, root, true);
    // The engines this server starts have a client that serves their turns: this one (ADR 0075).
    base::set_env(models::kServedByClient, "1");
    auto idx = open_index(root);
    auto o = project_tools(root, *idx, "mcp");
    // Agents of the program (ADR 0024): tickets started here and the turns of their agents.
    auto started = std::make_shared<std::map<std::string, Started>>();
    auto started_mu = std::make_shared<std::mutex>();
    auto turns = std::make_shared<models::McpTurns>(root);
    // Which client this server serves (ADR 0056): named by its registration (--client), else by its initialize.
    if (!client_id.empty()) turns->set_client(client_id);
    auto who = std::make_shared<std::string>(client_id);  // the client, as Karkas calls it; "" = unknown
    o.on_initialize = [turns, who](const std::string& client_name) {
      if (!client_id.empty()) return;
      auto id = models::mcp_client_from_info(client_name);
      *who = id;
      turns->set_client(id);
      spdlog::info("mcp: client \"{}\" -> {}", client_name, id.empty() ? std::string("unknown (serves every turn)") : id);
    };
    if (!only_agent && only_tools.empty()) {
      // The way back for a client that has no hook before each message: the project is kept before the first call, and again before the
      // first one after a check that passed, where the next task begins.
      auto at_work = std::make_shared<std::atomic<bool>>(false);
      o.before_call = [root, who, at_work] {
        if (at_work->exchange(true) || is_handed(root)) return;
        const auto cfg = project::load_config(root);
        if (!cfg || !cfg->tool() || models::keeps_by_hook(root, *who)) return;
        const auto name = who->empty() ? std::string("a client") : models::mcp_client_name(*who);
        if (const auto kept = edit::take_snapshot(root, "a task of " + name, fmt::format("mcp-{}", base::current_pid())); !kept) {
          spdlog::warn("mcp: the project could not be kept before the task: {}", kept.error().message);
        }
      };
      o.done = [check = o.done, at_work](const std::string& summary, const std::string& ask) {
        auto said = check(summary, ask);
        if (said && said->starts_with("DONE")) *at_work = false;
        return said;
      };
    }
    auto mode_of = [root] {
      auto cfg = project::load_config(root);
      return cfg && cfg->mcp() ? std::string("mcp") : std::string("api");
    };
    auto launch = [root, started, started_mu](const std::string& id, std::vector<std::string> args) -> Result<std::string> {
      auto log = root / ".karkas" / "mcp" / (id + ".log");
      auto pid = spawn_engine(root, args, log);
      if (!pid) return std::unexpected(pid.error());
      std::lock_guard lock(*started_mu);
      (*started)[id] = Started{*pid, log.string(), false, 0};
      return std::string();
    };
    auto next_steps = [root, mode_of, turns](const std::string& id) {
      auto cfg = project::load_config(root);
      if (cfg && !cfg->mcp_launch.empty() && cfg->mcp_launch != "auto" && (cfg->mcp() || !mcp_tiers_used(*cfg).empty())) {
        return fmt::format("Karkas serves its agents' turns itself ([agents] launch = \"{}\"), so do not serve them. "
                           "Wait for the end with kk_agent_next(list=true, wait_s=300) until {} has ended, then report its result.",
                           cfg->mcp_launch, id);
      }
      if (mode_of() == "mcp") {
        bool claude_subagents = cfg && cfg->mcp_claude_only();
        // The first run is named here: no list call is needed to hand it on (token-cost-notes 3).
        if (auto first = turns->first_run(id, 20); !first.empty()) {
          if (claude_subagents) {
            return fmt::format("Its first {}. Hand it to a new subagent of that name with the task \"serve karkas run <run>\"; do not "
                               "serve it yourself. Each subagent names the run that follows; kk_agent_next(list=true, wait_s=300) when "
                               "none is named.",
                               first);
          }
          return fmt::format("Its first {}. Serve it with kk_agent_next(run=\"<run>\") and kk_agent_act until it ends "
                             "(or hand it to a subagent if your client supports subagents).",
                             first);
        }
        return fmt::format("Its agents start now and wait for their model (mode mcp). kk_agent_next(list=true, wait_s=300) names the "
                           "run that waits; serve each run with kk_agent_next / kk_agent_act until {} ended.",
                           id);
      }
      return fmt::format("Its agents work through the API (mode api). Follow it with kk_ticket_view(id=\"{}\") or kk_agent_next(list=true).{}",
                         id, mixed_note(root));
    };
    o.start_ticket = [root, launch, next_steps](const std::string& kind, const std::string& text, const std::vector<std::string>& facts,
                                                const std::string& block, const std::string& agent) -> Result<std::string> {
      if (base::trim(text).empty()) return kk::fail("mcp", "text is required");
      // A request limited to blocks (docs/adr/0034): they must exist now, not fail in the background.
      auto schema = project::load_schema(root);
      if (!schema) return std::unexpected(schema.error());
      auto checked = project::checked_scope(block, *schema);
      if (!checked) return kk::fail("mcp", checked.error().message);
      const std::string scope = *checked;
      if (!agent.empty() && !project::is_ticket_agent(agent)) return kk::fail("mcp", "agent is worker, tester or architect");
      project::TicketStore store(root);
      auto t = store.create(kind == "bug" ? project::TicketKind::Bug : project::TicketKind::Feature, "human", text, facts, scope, agent);
      if (!t) return std::unexpected(t.error());
      if (auto r = launch(t->id, {"ticket", "run", t->id}); !r) return std::unexpected(r.error());
      return fmt::format("created {} ({}{}). {}", t->id, kind, scope.empty() ? "" : ", limited to " + scope, next_steps(t->id));
    };
    o.run_ticket = [root, launch, next_steps](const std::string& id, bool force, const std::string& note,
                                              const std::string& agent) -> Result<std::string> {
      if (!agent.empty() && !project::is_ticket_agent(agent)) return kk::fail("mcp", "agent is worker, tester or architect");
      bool message = !base::trim(note).empty();
      // Said now, not after a start that ends at once with nobody told why.
      if (auto t = project::TicketStore(root).load(id); !t) {
        return std::unexpected(t.error());
      } else if (t->status.value == "closed" && !force && !message) {
        return kk::fail("mcp", id + " is closed; force=true reopens it (or give the user's message in note)");
      }
      std::vector<std::string> args = {"ticket", "run", id};
      if (force) args.emplace_back("--force");
      if (!agent.empty()) args.insert(args.end(), {"--agent", agent});
      if (message) args.insert(args.end(), {"--note", note});  // the user's message: a fact of the ticket, the run forced
      if (auto r = launch(id, args); !r) return std::unexpected(r.error());
      return fmt::format("{} runs again{}. {}", id, message ? " with the user's message as its fact" : "", next_steps(id));
    };
    // The user's prototype (docs/adr/0035): view, set from the user's words, send to the architect.
    o.prototype = [root, launch, mode_of](const std::string& action, const std::string& sketch_json) -> Result<std::string> {
      auto schema = project::load_schema(root);
      if (!schema) return std::unexpected(schema.error());
      auto shape = agents::shape_of(*schema);
      if (action == "view") {
        auto s = agents::load_sketch(root);
        if (!s) return std::unexpected(s.error());
        if (s->empty()) return std::string("no prototype yet: the user draws one in karkas-gui (schema toolbar: Prototype), or write one with action=set\n");
        return agents::sketch_report(*s, shape);
      }
      if (action == "set") {
        auto parsed = agents::sketch_from_json(sketch_json);
        if (!parsed) return std::unexpected(parsed.error());
        auto s = std::move(*parsed);
        if (!s.scope.empty() && !shape.groups.contains(s.scope)) return kk::fail("mcp", "level " + s.scope + " is not a group of the schema");
        if (auto why = agents::sketch_problems(s, shape.blocks); !why.empty()) return kk::fail("mcp", why);
        agents::lay_out_sketch(s);
        bool replaced = false;
        if (auto old = agents::load_sketch(root); old && !old->empty()) replaced = true;
        if (auto w = agents::save_sketch(root, s); !w) return std::unexpected(w.error());
        return fmt::format("prototype saved ({} blocks, {} dependencies{}). The user sees it in karkas-gui (schema toolbar: "
                           "Prototype), can move and edit it, and approves it there; call action=send only when the user asked "
                           "to build it now.\n{}",
                           s.blocks.size(), s.links.size(), replaced ? "; it replaced the previous prototype" : "", agents::sketch_text(s));
      }
      if (action == "send") {
        auto s = agents::load_sketch(root);
        if (!s) return std::unexpected(s.error());
        if (s->empty()) return kk::fail("mcp", "no prototype: write one with action=set or let the user draw it in karkas-gui");
        auto plan = agents::plan_prototype_send(*s, shape, !schema->project.idea.value.empty());
        if (!plan.error.empty()) return kk::fail("mcp", plan.error);
        if (auto r = launch("prototype", plan.args); !r) return std::unexpected(r.error());
        std::string what = plan.sent == "design"   ? "the architect designs the top level from the idea and the prototype (karkas design --sketch)"
                           : plan.sent == "expand" ? "the architect expands " + s->scope + " from the prototype (karkas expand --sketch)"
                                                   : "the orchestrator adds what the prototype shows as a change (a ticket" +
                                                         (s->scope.empty() ? std::string(")") : ", limited to " + s->scope + ")");
        std::string serve = mode_of() == "mcp" ? " Its agents wait for their model (mode mcp): kk_agent_next(list=true) names each run and the subagent to hand it to." : mixed_note(root);
        return fmt::format("started in the background: {}.{} The result names what is kept, renamed or left out and the "
                           "architect's variants (C-NNNN) for the user to approve or reject; kk_prototype(action=view) shows the "
                           "check afterwards.",
                           what, serve);
      }
      return kk::fail("mcp", "action is view, set or send");
    };
    o.implement = [root, launch, mode_of](const std::string& target) -> Result<std::string> {
      auto id = "implement-" + target;
      if (auto r = launch(id, {"implement", target}); !r) return std::unexpected(r.error());
      if (mode_of() == "mcp") {
        return fmt::format("implement {} started in the background. Its testers and workers wait for their model (mode mcp): "
                           "kk_agent_next(list=true, wait_s=300) names each run that waits and its subagent; hand each run to a new "
                           "subagent of that name, until {} ended.",
                           target, id);
      }
      return fmt::format("implement {} started in the background (mode api); kk_agent_next(list=true) says when it ended.{}", target,
                         mixed_note(root));
    };
    // Notes which started processes have exited (caller holds started_mu).
    auto reap = [started] {
      for (auto& [id, s] : *started) {
        if (s.done) continue;
#ifdef _WIN32
        if (auto code = s.pid ? s.pid->try_wait() : std::optional<int>(1)) {
          s.done = true;
          s.exit_code = *code;
        }
#else
        int status = 0;
        if (waitpid(s.pid, &status, WNOHANG) == s.pid) {
          s.done = true;
          s.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
        }
#endif
      }
    };
    turns->tickets_running = [started, started_mu, reap] {
      std::lock_guard lock(*started_mu);
      if (started->empty()) return -1;
      reap();
      int running = 0;
      for (const auto& [id, s] : *started) running += s.done ? 0 : 1;
      return running;
    };
    turns->tickets_status = [root, started, started_mu, reap] {
      std::lock_guard lock(*started_mu);
      reap();
      std::string out;
      for (auto& [id, s] : *started) {
        if (!s.done) {
          out += fmt::format("{}: its agents are working (log {}).\n", id, s.log);
          continue;
        }
        if (!id.starts_with("T-")) {  // a command, not a ticket (kk_implement)
          out += fmt::format("{}: ended with exit code {}; its output is in {}.\n", id, s.exit_code, s.log);
          continue;
        }
        // The result an ended ticket's client reports from (ADR 0029), whole the first time only (bugs.txt 25).
        out += models::ended_ticket_text(root, id, s.exit_code, s.log, s.reported);
      }
      return out;
    };
    o.agent_next = [turns](const std::string& run, int wait_s, bool list, const std::string& after, const std::vector<std::string>& seen) {
      return turns->next(run, wait_s, list, after, seen);
    };
    o.agent_act = [turns](const std::string& turn, const std::string& text, const std::string& calls, int wait_s) {
      return turns->act(turn, text, calls, wait_s);
    };
    o.on_stop = [root, turns, started, started_mu, reap] {
      turns->stop();
      // Gracefully wait for any background engine processes started by this MCP session (BUG-05):
      // first give them a short window to finish naturally (e.g. flushing report/stats after the last turn),
      // then in pure MCP mode (where this server was the only thing serving turns) send SIGTERM so they
      // clean up .lock, runs/active, and mcp/turns files cleanly instead of stranding them on disk.
      auto any_running = [&] {
        std::lock_guard lock(*started_mu);
        reap();
        for (const auto& [id, s] : *started) {
          if (!s.done) return true;
        }
        return false;
      };
      if (!any_running()) return;
      auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
      while (any_running() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
      if (!any_running()) return;
      auto cfg = project::load_config(root);
      bool self_served = cfg && cfg->mcp() && cfg->mcp_launch.empty();
      if (!self_served) return;
      {
        std::lock_guard lock(*started_mu);
        reap();
        for (auto& [id, s] : *started) {
          if (s.done) continue;
#ifdef _WIN32
          if (s.pid) s.pid->kill_tree();
#else
          if (s.pid > 0) ::kill(s.pid, SIGTERM);
#endif
        }
      }
      auto stop_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
      while (any_running() && std::chrono::steady_clock::now() < stop_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
    };
    o.instructions = [root, mode_of, formulas = static_cast<bool>(o.spec_search)]() -> std::string {
      std::string_view file = mode_of() == "mcp" ? "prompts/mcp_instructions_agents.txt" : "prompts/mcp_instructions.txt";
      std::string text(base::trim(base::templates::get(file).value_or("")));
      // Mode api with MCP tiers on some levels or blocks: their runs need this client too (ADR 0055, ADR 0056).
      if (auto note = mixed_note(root); !note.empty()) text += note;
      if (formulas) {
        text += " This project has formulas of its parts: kk_spec_search finds the place of a task by what the code guarantees (state the task as claims), "
                "kk_spec_slice gives one part with what it may rely on, and after you changed a part kk_spec_mark says whether its formula still holds.";
      }
      return text;
    };
    // Where the AI of the user does the work there is nothing to start and nobody to serve (docs/adr/0123).
    if (const auto cfg = project::load_config(root); cfg && cfg->tool() && !only_agent) {
      o.start_ticket = nullptr;
      o.run_ticket = nullptr;
      o.implement = nullptr;
      o.agent_next = nullptr;
      o.agent_act = nullptr;
      o.on_stop = nullptr;
      o.sends_prototype = false;
      o.model_for = nullptr;
      o.model_hint = [root](const std::string& block) -> std::string {
        const auto schema = project::load_schema(root);
        return (schema ? project::pinned_section(block, project::pins_for(*schema, block)) : std::string()) + block_ai_text(root, block);
      };
      o.instructions = [root] {
        std::string text(base::trim(base::templates::get("prompts/mcp_instructions_tool.txt").value_or("")));
        const auto schema = project::load_schema(root);  // code nobody has cut has rules of its own (docs/adr/0124)
        if (schema && std::ranges::any_of(schema->blocks, [](const project::Block& b) { return b.box == project::Box::Open; })) {
          text += "\n" + std::string(base::trim(base::templates::get("prompts/mcp_instructions_box.txt").value_or("")));
        }
        return text;
      };
    }
    if (only_agent) {
      o.only_agent_tools = true;
      o.instructions = [] {
        return std::string(
            "This server hands you the turns of one run of Karkas's agents: kk_agent_next(run=...) takes the turn, "
            "kk_agent_act answers it with calls of the agent's tools and returns the next turn, until the run ends.");
      };
    }
    if (!only_tools.empty()) {
      o.only_tools = only_tools;
      o.instructions = [] { return std::string("What the blocks of this project guarantee and rely on, in claims made of the words of its dictionary."); };
    }
    mcp::Server server(*idx, o);
    // An agent that looks for a tool nobody offers would go on without it, and nobody would notice.
    for (const auto& t : only_tools) {
      if (!base::contains(server.tools_json(), "\"" + t + "\"")) die("this project offers no tool " + t);
    }
    std::ios::sync_with_stdio(false);
    std::exit(server.serve(std::cin, std::cout));
  });
});

}  // namespace
}  // namespace kk::cli
