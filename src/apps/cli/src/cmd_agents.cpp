// Commands that run agents (appendix G): design, expand, approve, implement, task, debug,
// ask, ticket, change.
#include <fmt/format.h>

#include <iostream>
#include <mutex>

#include "app.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/requests.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/health.hpp"
#include "kk/project/config.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::cli {

void needs_agents(App& app) {
  if (!project::own_agents_on()) die(project::kOwnAgentsOff);
  const auto cfg = project::load_config(app.root());
  if (cfg && cfg->tool()) {
    die("Karkas's own agents are off in this project: give the task to your AI (karkas ai connect claude), or turn them on with: karkas mode mcp");
  }
}

std::unique_ptr<agents::Engine> engine(App& app, bool says_client) {
  stop_gently();
  auto root = app.root();
  setup_logging(app, root, false);
  auto cfg = project::load_config(root);
  if (!cfg) die(cfg.error().str());
  models::DiscoverOptions found;
  found.project_root = root;
  if (cfg->mcp() && !models::resolve_launch(*cfg, found).empty()) {
    if (says_client) std::cerr << "· mode mcp: the client of the agents' turns starts by itself ([agents] launch)\n";
  } else if (cfg->mcp()) {
    // An MCP client that runs this command in its own foreground waits on itself: the agents'
    // turns wait for that very client (free-AI log: `karkas approve` in OpenCode's shell, the
    // architects cancelled after its 60 s timeout, twice).
    std::cerr << "· mode mcp: the agents' turns wait for an MCP client (kk_agent_next / kk_agent_act). A client that runs "
                 "this command itself must run it in the background (or use kk_implement / kk_ticket_run), or it waits on itself.\n";
  }
  agents::EngineOptions o;
  o.analyzer = analyzer();
  o.progress = [](const std::string& m) { std::cerr << "· " << m << "\n"; };
  o.library = [root] { say_fresh_library(root); };
  auto e = agents::Engine::create(root, *cfg, o);
  if (!e) die(e.error().str());
  return std::move(*e);
}

void out(const Result<std::string>& r) {
  if (!r && r.error().code == "cancelled") die(r.error().message, 130);  // like a shell after Ctrl+C
  if (!r) die(r.error().str());
  std::cout << *r;
}

namespace {

// The prototype as a task for the orchestrator: read when its turn has come, and given from then on.
Result<std::string> sketched_task(App& app, const std::string& agent) {
  const auto root = app.root();
  auto sk = agents::load_sketch(root);
  if (!sk) return std::unexpected(sk.error());
  if (sk->empty()) die("no prototype: draw one in karkas-gui (Prototype mode) first");
  const auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  const auto plan = agents::plan_prototype_send(*sk, agents::shape_of(*schema), !schema->project.idea.value.empty());
  if (!plan.error.empty()) die(plan.error);
  if (plan.sent != "task") die("the level of the prototype has no blocks yet: karkas " + base::join(plan.args, " "));
  auto e = engine(app);
  if (sk->sent.empty()) sk->sent = plan.sent;
  sk->sent_at = base::unix_now();
  if (auto saved = agents::save_sketch(root, *sk); !saved) return std::unexpected(saved.error());
  return e->task(plan.text, plan.blocks, agent);
}

AutoRegister reg([](CLI::App& cli, App& app) {
  static std::string idea, block, what, text, origin = "human", id, at, question;
  static bool all = false, path = false;
  static std::vector<std::string> facts;

  auto* design = cli.add_subcommand("design", "architect: design the top level from an idea, or change the cards a project has (stops for approval)");
  design->add_option("idea", idea, "one-line idea (default: the prototype's idea, else the idea of project.ksl); in a project with an idea and cards: what to change in them");
  static bool sketch = false;
  design->add_flag("--sketch", sketch, "from the human's prototype in .karkas/prototype.json (drawn in karkas-gui)");
  design->callback([&app] {
    needs_agents(app);
    auto e = engine(app);
    if (!sketch) return out(e->design(idea));
    auto sk = agents::load_sketch(app.root());
    if (!sk) die(sk.error().str());
    if (sk->empty()) die("no prototype: draw one in karkas-gui (Prototype mode) first");
    out(e->design(idea, &*sk));
  });

  // karkas adapt (docs/adr/0061): the architect makes an imported schema meaningful.
  auto* adapt = cli.add_subcommand("adapt", "architect: make an imported schema meaningful — purposes, names, sub-groups, guarantees (ADR 0061)");
  static std::string adapt_scope = "all";
  static bool adapt_direct = false, adapt_apply = false, adapt_dry = false;
  adapt->add_option("group", adapt_scope, "a group, or all (default) for the whole project, top down");
  adapt->add_flag("--direct", adapt_direct, "one answer per group from its context, without reading code (cheaper)");
  adapt->add_flag("--apply", adapt_apply, "apply each group's edit script at once (otherwise written to .karkas/adapt/ for karkas edit batch)");
  adapt->add_flag("--dry-run", adapt_dry, "only show which groups would be adapted and the estimated tokens");
  adapt->callback([&app] {
    needs_agents(app);
    auto e = engine(app);
    auto est = e->adapt_estimate(adapt_scope, adapt_direct);
    if (!est) die(est.error().str());
    std::cout << *est;
    if (adapt_dry) return;
    out(e->adapt(adapt_scope, adapt_direct, adapt_apply));
  });

  auto* expand = cli.add_subcommand("expand", "architect: expand a group into children, or write the api/ of a leaf");
  expand->add_option("block", block, "block id");
  expand->add_flag("--all", all, "expand every group without children and every leaf without api/");
  expand->add_flag("--sketch", sketch, "from the human's prototype of this group in .karkas/prototype.json");
  expand->callback([&app] {
    needs_agents(app);
    if (!all && block.empty()) die("expand <block> or expand --all");
    auto e = engine(app);
    if (!sketch) return out(e->expand(all ? (block.empty() ? "all" : block) : block, all));
    auto sk = agents::load_sketch(app.root());
    if (!sk) die(sk.error().str());
    if (sk->empty()) die("no prototype: draw one in karkas-gui (Prototype mode) first");
    out(e->expand(block, all, &*sk));
  });

  auto* approve = cli.add_subcommand("approve", "approve L0, the api/ (freeze), or a change C-NNNN");
  approve->add_option("what", what, "L0 | api | C-NNNN")->required();
  approve->add_option("block", block, "with api: only this subtree");
  approve->callback([&app] { out(engine(app)->approve(what, block)); });

  auto* implement = cli.add_subcommand("implement", "testers and workers implement leaves, then the composition root");
  implement->add_option("target", block, "block id or all")->required();
  implement->callback([&app] {
    needs_agents(app);
    out(engine(app)->implement(block));
  });

  auto* task = cli.add_subcommand("task", "a feature or change request through the orchestrator");
  task->add_option("description", text, "what to do");
  task->add_flag("--sketch", sketch, "what the human drew in .karkas/prototype.json on a level that has blocks, as far as the schema lacks it");
  static std::vector<std::string> scopes;
  static std::string agent;
  auto limits = [](CLI::App* c) {
    c->add_option("--block", scopes, "only this block and the blocks inside it may change; repeat it for several blocks (or a,b)");
    c->add_option("--agent", agent, "the agent that takes the request at the block the orchestrator picks: worker | tester | architect");
  };
  limits(task);
  task->callback([&app] {
    needs_agents(app);
    if (sketch && (!text.empty() || !scopes.empty())) die("with --sketch the task is what was drawn, limited to its level: no other words and no --block");
    if (sketch) return out(sketched_task(app, agent));
    if (text.empty()) die("say what should be done: karkas task \"...\"");
    out(engine(app)->task(text, base::join(scopes, ", "), agent));
  });

  auto* debug = cli.add_subcommand("debug", "debug by descending the schema: symptom + facts");
  debug->add_option("symptom", text, "symptom in the user's words")->required();
  debug->add_option("--fact", facts, "observed fact (failing test, probe value); repeatable");
  debug->add_option("--origin", origin, "human | tester | orchestrator");
  limits(debug);
  debug->callback([&app] {
    needs_agents(app);
    out(engine(app)->debug(text, facts, origin, base::join(scopes, ", "), agent));
  });

  auto* ask = cli.add_subcommand("ask", "ask one short question to the agent of a block");
  ask->add_option("block", block, "block id")->required();
  ask->add_option("question", question, "question")->required();
  ask->add_option("--ticket", id, "append the answer to this ticket");
  ask->callback([&app] {
    needs_agents(app);
    out(engine(app)->ask(block, question, id));
  });

  auto* ticket = cli.add_subcommand("ticket", "tickets: list | show <id> [--path [--at <block>]] | run <id> [--force] | close <id>");
  ticket->require_subcommand(1);
  auto* list = ticket->add_subcommand("list", "all tickets");
  list->callback([&app] {
    project::TicketStore store(app.root());
    auto all_t = store.list();
    if (!all_t) die(all_t.error().str());
    for (const auto& t : *all_t) {
      std::cout << fmt::format("{}  {:<8} {:<10} {}\n", t.id, t.kind.value, t.status.value,
                               t.symptom.set ? t.symptom.value : t.task.value);
    }
    if (all_t->empty()) std::cout << "(no tickets)\n";
  });
  auto* show = ticket->add_subcommand("show", "a ticket file, or the path view an agent gets");
  show->add_option("id", id, "T-NNNN")->required();
  show->add_flag("--path", path, "path view (10.1)");
  show->add_option("--at", at, "block of the path view (default: the last pick)");
  show->callback([&app] {
    project::TicketStore store(app.root());
    auto t = store.load(id);
    if (!t) die(t.error().str());
    if (!path) {
      std::cout << project::write_ticket(*t);
      return;
    }
    std::string where = at;
    if (where.empty()) {
      where = "root";
      for (const auto& e : t->trail) {
        if (e.type == project::TrailEntry::Type::Level && !e.get("pick").empty()) where = e.get("pick");
      }
    }
    std::cout << project::path_view(*t, where);
  });
  auto* close = ticket->add_subcommand("close", "close a ticket by hand (its cause was resolved outside the agents)");
  close->add_option("id", id, "T-NNNN")->required();
  close->add_option("--note", text, "why it is closed");
  close->callback([&app] {
    project::TicketStore store(app.root());
    auto lock = store.lock(id, "karkas ticket close");
    if (!lock) die(lock.error().str());
    auto t = store.load(id);
    if (!t) die(t.error().str());
    if (t->status.value == "closed") {
      std::cout << id << " is closed already\n";
      return;
    }
    if (auto r = store.add_result(id, {{"status", "closed", {}, 0}, {"note", text.empty() ? "closed by a human" : text, {}, 0}}); !r) {
      die(r.error().str());
    }
    if (auto r = store.set_status(id, project::TicketStatus::Closed); !r) die(r.error().str());
    std::cout << id << " closed\n";
    // Pins kept only while this ticket ran come off (docs/adr/0059).
    if (auto schema = project::load_schema(app.root())) {
      for (const auto& ref : project::release_pins(*schema, id)) std::cout << "unpinned " << ref << "\n";
    }
    // A request whose ticket this was is done now (docs/adr/0064).
    for (const auto& q : edit::finish_requests(app.root())) std::cout << q << ": done\n";
  });
  // The graph of tickets (docs/adr/0063).
  auto* ready = ticket->add_subcommand("ready", "tickets ready to run (their needs closed), which can run together, who waits for whom");
  ready->callback([&app] {
    project::TicketStore store(app.root());
    auto tickets = store.list();
    if (!tickets) die(tickets.error().str());
    auto schema = project::load_schema(app.root());
    std::cout << project::ticket_graph_text(project::ticket_graph(*tickets, schema ? &*schema : nullptr));
  });
  // Ready tickets side by side (docs/adr/0063): each in a karkas process of its own (an engine, an index
  // connection, a sandbox per ticket); a batch shares no block.
  auto* run_ready = ticket->add_subcommand("run-ready", "run the ready tickets: the ones that share no block at the same time, then the ones they unblock");
  static int parallel = 2;
  run_ready->add_option("--parallel", parallel, "tickets at the same time (default 2)")->check(CLI::Range(1, 16));
  run_ready->callback([&app] {
    needs_agents(app);
    auto schema = project::load_schema(app.root());
    std::mutex out_mu;
    auto runs = project::run_ready_tickets(app.root(), schema ? &*schema : nullptr, parallel, [&](const std::string& one) {
      {
        std::lock_guard lk(out_mu);
        std::cout << one << ": started\n" << std::flush;
      }
      base::RunOptions o;
      o.argv = {base::self_executable().string(), "ticket", "run", one};
      o.cwd = app.root();
      o.clean_env = false;  // the agents need the user's keys and settings, as in karkas ticket run
      o.timeout = std::chrono::hours(6);
      auto r = base::run(o);
      std::lock_guard lk(out_mu);
      for (const auto& line : base::split(r ? r->output : r.error().message, '\n')) std::cout << "  " << one << " | " << line << "\n";
    });
    if (runs.empty()) {
      std::cout << "no ready tickets (karkas ticket ready shows who waits for whom)\n";
      return;
    }
    for (const auto& r : runs) std::cout << r.id << ": " << r.status << "\n";
  });

  auto* add = ticket->add_subcommand("add", "create a ticket without running it (to plan the order with --needs)");
  static std::string add_kind = "feature", add_text, add_parent;
  static std::vector<std::string> add_needs, add_scope;
  add->add_option("kind", add_kind, "feature | bug")->required();
  add->add_option("text", add_text, "the task, or the symptom of a bug")->required();
  add->add_option("--scope", add_scope, "only this block and the blocks inside it may change (repeatable)");
  add->add_option("--needs", add_needs, "a ticket that must be closed first (repeatable)");
  add->add_option("--parent", add_parent, "the bigger ticket this one is part of");
  add->callback([&app] {
    if (add_kind != "feature" && add_kind != "bug") die("kind is feature or bug");
    project::TicketStore store(app.root());
    auto t = store.create(add_kind == "bug" ? project::TicketKind::Bug : project::TicketKind::Feature, "human", add_text, {}, base::join(add_scope, ", "));
    if (!t) die(t.error().str());
    if (!add_needs.empty() || !add_parent.empty()) {
      if (auto r = store.set_links(t->id, add_needs, add_parent); !r) die(r.error().str());
    }
    std::cout << "created " << t->id << " (run it with karkas ticket run " << t->id << ")\n";
  });
  auto* link = ticket->add_subcommand("link", "what a ticket waits for (--needs, repeatable) and the ticket it is part of (--parent)");
  static std::string link_id, link_parent;
  static std::vector<std::string> link_needs;
  link->add_option("id", link_id, "T-NNNN")->required();
  link->add_option("--needs", link_needs, "a ticket that must be closed first (replaces the list)");
  link->add_option("--parent", link_parent, "the bigger ticket this one is part of");
  link->callback([&app] {
    project::TicketStore store(app.root());
    if (auto r = store.set_links(link_id, link_needs, link_parent); !r) die(r.error().str());
    std::cout << link_id << ": needs " << (link_needs.empty() ? std::string("nothing") : base::join(link_needs, ", "))
              << (link_parent.empty() ? std::string() : ", part of " + link_parent) << "\n";
  });

  auto* run = ticket->add_subcommand("run", "continue an open ticket");
  run->add_option("id", id, "T-NNNN")->required();
  static bool force = false;
  run->add_flag("--force", force, "run even if the last run is blocked on a human and nothing changed since");
  static std::string note;
  run->add_option("--note", note, "a message about the ticket: added as a fact \"human: ...\", then the ticket runs (forced)");
  run->add_option("--agent", agent, "the agent that takes it at the block the orchestrator picks: worker | tester | architect");
  run->callback([&app] {
    needs_agents(app);
    out(engine(app)->run_ticket(id, force, note, agent));
  });

  auto* change = cli.add_subcommand("change", "schema changes: list | show <id> | reject <id>");
  change->require_subcommand(1);
  auto* clist = change->add_subcommand("list", "all changes");
  clist->callback([&app] {
    edit::ChangeStore store(app.root());
    auto all_c = store.list();
    if (!all_c) die(all_c.error().str());
    for (const auto& c : *all_c) std::cout << fmt::format("{}  {:<9} {}  ({})\n", c.id, c.status.value, c.reason.value, c.from.value);
    if (all_c->empty()) std::cout << "(no changes)\n";
  });
  auto* cshow = change->add_subcommand("show", "the change and the card diff it would make");
  cshow->add_option("id", id, "C-NNNN")->required();
  cshow->callback([&app] {
    edit::ChangeStore store(app.root());
    auto c = store.load(id);
    if (!c) die(c.error().str());
    std::cout << project::write_change(*c) << "\n" << edit::preview_diff(app.root(), c->diff);
  });
  auto* reject = change->add_subcommand("reject", "reject a pending change");
  reject->add_option("id", id, "C-NNNN")->required();
  reject->callback([&app] { out(engine(app)->reject(id)); });
});

}  // namespace
}  // namespace kk::cli
