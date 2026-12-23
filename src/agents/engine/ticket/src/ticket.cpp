#include "kk/agents/ticket.hpp"

#include "ticket_run.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/approve.hpp"
#include "kk/agents/architect.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/notes_agent.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/tickets.hpp"
#include "kk/project/validate.hpp"

namespace kk::agents {

Result<std::string> notes(Desk& desk, const std::string& request, const std::string& scope, std::vector<Said> before) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  if (!project::is_notes_project(s->project)) return kk::fail("notes", "not a notes project (project.ksl: lang notes)");
  if (base::trim(request).empty()) return kk::fail("notes", "an empty request");
  const auto about = project::scope_blocks(scope);
  for (const auto& id : about) {
    if (s->find(id) == nullptr) return kk::fail("notes", "no note or topic " + id);
  }
  AgentSpec spec;
  spec.role = Role::Worker;
  spec.role_name = "notes";
  spec.block = about.empty() ? std::string() : about.front();
  spec.tier = desk.tier_for("notes", "medium", spec.block);
  spec.system_text = desk.prompt("notes", {});
  spec.context_text = notes_overview(*s, "");
  spec.history = std::move(before);
  std::string task = "Request of the human: " + std::string(base::trim(request)) + "\n";
  if (about.size() > 1) task += "The human selected these notes and topics: change only them and the notes inside them.\n";
  for (const auto& id : about) {
    const auto* b = s->find(id);
    task += fmt::format("The request is about the {} {} \"{}\"{}.\n", b->kind == project::BlockKind::Group ? "topic" : "note", b->id,
                        b->purpose.value, b->kind == project::BlockKind::Group ? "" : " (read_note shows its text)");
  }
  spec.task_text = task;
  spec.max_steps = std::max(desk.cfg.max_steps_worker, 12);
  spec.max_tokens = desk.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  desk.say(fmt::format("notes assistant ({}): {}", spec.tier, shorten(std::string(base::trim(request)), 80)));
  NotesToolHost host(*s, scope);
  auto res = desk.run(spec, host);
  if (res.outcome == "cancelled") return kk::fail("cancelled", "stopped: the proposal was not made");
  if (res.outcome == "error" && host.edits().empty()) return kk::fail("notes", "the assistant failed: " + res.error);
  std::string out;
  std::string answer = host.answer().empty() ? res.final_text : host.answer();
  if (!answer.empty()) out += std::string(base::trim(answer)) + "\n";
  if (!res.terminal()) out += fmt::format("(the assistant stopped: {}{})\n", res.outcome, res.error.empty() ? "" : ", " + res.error);
  if (!host.edits().empty()) {
    NotesProposal p;
    p.request = std::string(base::trim(request));
    p.scope = scope;
    p.summary = host.summary().empty() ? fmt::format("{} edits", host.edits().size()) : host.summary();
    p.edits = host.edits();
    auto made = NotesProposalStore(desk.root).create(std::move(p));
    if (!made) return std::unexpected(made.error());
    std::vector<std::string> what;
    for (const auto& e : made->edits) what.push_back((e.kind == "write" ? "~ " : "+ ") + e.id);
    out += fmt::format("proposal {}: {} ({})\n", made->id, made->summary, base::join(what, ", "));
    if (desk.cfg.auto_approve) {
      auto r = approve_notes_proposal(desk.root, made->id);
      out += r ? "auto: " + *r : "auto: not applied: " + r.error().message + "\n";
      desk.reindex();
    } else {
      out += fmt::format("next: karkas proposal show {0}   karkas proposal approve {0}   karkas proposal reject {0}\n", made->id);
    }
  }
  out += fmt::format("cost ${:.4f} · {} steps · {}\n", res.cost, res.steps, res.model);
  return out;
}

VoidResult checked_agent(const std::string& agent) {
  if (agent.empty() || project::is_ticket_agent(agent)) return {};
  return kk::fail("ticket", "no agent " + agent + " to name for a request: worker, tester or architect");
}

Result<std::string> task(Desk& desk, const std::string& description, const std::string& scope,
                             const std::string& agent) {
  // A notes project has no tickets of code: its requests go to the notes assistant (docs/adr/0039).
  if (auto s = desk.schema(); s && project::is_notes_project(s->project)) return notes(desk, description, scope);
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  auto sc = project::checked_scope(scope, *s);
  if (!sc) return std::unexpected(sc.error());
  if (auto a = checked_agent(agent); !a) return std::unexpected(a.error());
  auto t = desk.tickets.create(project::TicketKind::Feature, "human", description, {}, *sc, agent);
  if (!t) return std::unexpected(t.error());
  desk.say("created " + t->id);
  return run_ticket(desk, t->id);
}

Result<std::string> debug(Desk& desk, const std::string& symptom, const std::vector<std::string>& facts,
                              const std::string& origin, const std::string& scope, const std::string& agent) {
  if (auto s = desk.schema(); s && project::is_notes_project(s->project)) {
    return kk::fail("notes", "notes have no code to debug: write a request to the notes assistant (karkas notes \"...\")");
  }
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  auto sc = project::checked_scope(scope, *s);
  if (!sc) return std::unexpected(sc.error());
  if (auto a = checked_agent(agent); !a) return std::unexpected(a.error());
  auto t = desk.tickets.create(project::TicketKind::Bug, origin, symptom, facts, *sc, agent);
  if (!t) return std::unexpected(t.error());
  desk.say("created " + t->id);
  return run_ticket(desk, t->id);
}

namespace {

// The cards without errors, or why no agent may start. They are the architect's until the human approves L0, and with Auto
// after it (docs/adr/0086): it corrects them here.
Result<project::Schema> cards_in_order(Desk& desk, const project::Ticket& t) {
  const std::string& id = t.id;
  auto s0 = desk.schema();
  if (!s0) return std::unexpected(s0.error());
  // Named here: karkas-gui shows this text, and its user has no terminal for `karkas check`.
  auto issues = project::check_schema(*s0);
  std::string waits_for;
  if (project::has_errors(issues)) {
    // The cards are the architect's until the human approves L0, and with Auto after it (docs/adr/0086): it corrects them
    // here. Approved cards, and those outside the scope of the ticket, are the human's.
    const auto scope = t.scope.set ? project::scope_blocks(t.scope.value) : std::vector<std::string>{};
    const bool inside = std::all_of(issues.begin(), issues.end(), [&](const project::Issue& i) {
      return i.severity != 'E' || scope.empty() || (!i.block.empty() && project::in_scope(scope, i.block));
    });
    const auto st = project::StateStore(desk.root).load();
    if (inside && (desk.cfg.auto_approve || (st && st->l0_hash.empty()))) {
      desk.say(id + ": the cards have errors, the architect corrects them first");
      const auto done = correct_cards(desk, *s0, id, scope);
      if (!done.files.empty()) desk.note(id, "the architect corrected the cards: " + done.files);
      if (done.cancelled) return kk::fail("cancelled", id + " stopped by the user while the cards were corrected");
      if (!done.error.empty()) desk.note(id, "the architect could not correct the cards: " + shorten(done.error, 300));
      if (!done.change.empty() && desk.cfg.auto_approve) {
        auto a = approve(desk, done.change);
        desk.note(id, a ? done.change + " approved automatically (auto_approve)"
                        : fmt::format("auto-approval of {} failed: {}", done.change, shorten(a.error().message, 200)));
      } else if (!done.change.empty()) {
        waits_for = fmt::format("The architect proposes {0} for it: karkas approve {0}, then run the ticket again.\n", done.change);
      }
      s0 = desk.schema();
      if (!s0) return std::unexpected(s0.error());
      issues = project::check_schema(*s0);
    }
  }
  if (project::has_errors(issues)) {
    std::string text = "schema errors (E) block the agents; fix the cards:\n";
    std::size_t errors = 0;
    for (const auto& i : issues) {
      if (i.severity != 'E') continue;
      if (++errors <= 10) text += i.str() + "\n";
    }
    if (errors > 10) text += fmt::format("... and {} more (karkas check lists all)\n", errors - 10);
    return kk::fail("ticket", text + (waits_for.empty() ? kCorrectCards : waits_for));
  }
  return s0;
}

}  // namespace

Result<std::string> run_ticket(Desk& desk, const std::string& id, bool force, const std::string& note,
                                   const std::string& named) {
  if (auto a = checked_agent(named); !a) return std::unexpected(a.error());
  auto lock = desk.tickets.lock(id, "karkas run_ticket");
  if (!lock) return std::unexpected(lock.error());
  // The human's message about the ticket (the chat in ticket mode): a fact every agent sees, and
  // a reason to run again whatever the last run ended with.
  if (!base::trim(note).empty()) {
    if (auto r = desk.tickets.add_human_fact(id, note); !r) return std::unexpected(r.error());
    // Each message names its agent or none; a run without a message (after a stop, an approval) keeps it.
    if (auto r = desk.tickets.set_agent(id, named); !r) return std::unexpected(r.error());
    force = true;
    desk.say(id + ": the human's message added as a fact");
  } else if (!named.empty()) {
    if (auto r = desk.tickets.set_agent(id, named); !r) return std::unexpected(r.error());
  }
  auto t = desk.tickets.load(id);
  if (!t) return std::unexpected(t.error());
  // The graph of tickets (docs/adr/0063): a ticket waits until every ticket it needs is closed.
  if (auto waits = project::open_needs(*t, desk.tickets); !waits.empty() && !force) {
    return kk::fail("ticket", fmt::format("{} waits for {} (needs); run those first, or run it anyway with --force", id,
                                          base::join(waits, ", ")));
  }
  // A closed ticket runs again only on purpose (--force): its result did not convince the human, or
  // it closed too early (flappy T-0014 before its fix of the engine closed with its HUD part undone).
  if (t->status.value == "closed" && !force) return id + " is closed (karkas ticket run " + id + " --force reopens it)\n";
  // Statuses, drift and test freshness as the project is now (a human may have edited cards or
  // code since the last command): the agents' tools and notes read the index.
  desk.reindex();
  auto cards = cards_in_order(desk, *t);
  if (!cards) return std::unexpected(cards.error());
  // The same run twice gives the same answer: when the last run stopped on something only a
  // human resolves and nothing changed since, no model is started (ADR 0020).
  if (!force) {
    if (auto why = desk.blocked_reason(*t); !why.empty()) return kk::fail("ticket", why);
  }
  for (const auto& b : t->scope.set ? project::scope_blocks(t->scope.value) : std::vector<std::string>{}) {
    if (cards->find(b) == nullptr) {
      return kk::fail("ticket", fmt::format("{}: its scope {} is not a block any more (edit the ticket's scope line)", id, b));
    }
  }
  desk.set_status(id, project::TicketStatus::Descending);
  return TicketRun(desk, *t, std::move(*cards), force).run();
}

}  // namespace kk::agents
