#include "ticket_run.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <fmt/format.h>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/architect.hpp"
#include "kk/agents/ask.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/finding.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/router.hpp"
#include "kk/agents/schema_tools.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/team.hpp"
#include "kk/project/tickets.hpp"
#include "kk/project/validate.hpp"
#include "kk/shop/taking.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The fns a change names in a note of a block ("fn ships_destroyed() -> int64_t") without declaring
// them: no "+ fn ships_destroyed(" line for that block and none in its card (ADR 0029). One line per gap,
// for the orchestrator that amends the change.
std::vector<std::string> fns_only_in_notes(const project::Change& c, const project::Schema& s) {
  static const std::regex named(R"(\bfn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\()");
  static const std::regex declared(R"(^fn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\()");
  std::map<std::string, std::set<std::string>> fns;          // block -> fns the change declares
  std::map<std::string, std::vector<std::string>> in_notes;  // block -> fns its notes name
  std::string at;
  for (const auto& d : c.diff) {
    if (d.text.starts_with("@block ")) {
      at = std::string(base::trim(std::string_view(d.text).substr(7)));
      continue;
    }
    if (at.empty() || d.op != '+') continue;
    std::smatch m;
    if (std::regex_search(d.text, m, declared)) fns[at].insert(m[1].str());
    if (d.text.starts_with("note")) {
      for (auto it = std::sregex_iterator(d.text.begin(), d.text.end(), named); it != std::sregex_iterator(); ++it) {
        in_notes[at].push_back((*it)[1].str());
      }
    }
  }
  std::vector<std::string> gaps;
  for (const auto& [block, names] : in_notes) {
    const auto* b = s.find(block);
    for (const auto& n : names) {
      if (fns[block].contains(n) || (b != nullptr && b->port(n) != nullptr)) continue;
      gaps.push_back(fmt::format("{}: a note names fn {}() but the change declares no \"+ fn {}(...)\" line for it; add it, and a "
                                 "\"+ call {}:{}\" line to every block that will call it",
                                 block, n, n, block, n));
    }
  }
  return gaps;
}

// The blocks the human selected and the links between them: what the orchestrator decides over.
std::string selection_text(const project::Schema& s, const std::vector<std::string>& blocks) {
  std::string out = "\n--- the blocks the human selected\n";
  for (const auto& id : blocks) {
    const auto* b = s.find(id);
    if (b != nullptr) out += fmt::format("{} ({}): {}\n", id, b->kind ? project::to_string(*b->kind) : "block", b->purpose.value);
  }
  std::set<std::string> links;
  auto owner = [&](const std::string& id) -> std::string {
    for (const auto& b : blocks) {
      if (project::Schema::is_under(b, id)) return b;
    }
    return {};
  };
  for (const auto& l : s.links()) {
    auto from = owner(l.src_block), to = owner(l.dst_block);
    if (!from.empty() && !to.empty() && from != to) links.insert(from + " -> " + to);
  }
  if (!links.empty()) out += "links between them: " + base::join(std::vector<std::string>(links.begin(), links.end()), ", ") + "\n";
  return out;
}

}  // namespace

// The agent the human named takes the request at the block the orchestrator picked (docs/adr/0072).
TicketRun::Step TicketRun::named_agent(const Visit& at) {
  const auto* b = at.b;
  desk_.set_status(id_, project::TicketStatus::Fixing);
  const bool group = b->kind == project::BlockKind::Group;
  desk_.say(fmt::format("{}: the {} of {} takes the request", id_, agent_, current_));
  LeafOutcome lo;
  if (agent_ == "architect") {
    lo = run_architect(desk_, current_, id_);
  } else {
    const std::string job =
        "The human gave the request of the ticket to you, the tester of this block. Write or correct the tests it asks for; keep "
        "every other test and never weaken what one checks. Run test() and report done when the tests pass. When a test is right "
        "and fails because the code breaks what it checks, keep the test and report done with the failure in cause: you do not "
        "change code.";
    lo = b->external() ? run_behavior_tester(desk_, current_, id_, fmt::format("Ticket {}: {}\n{}", id_, request_of(*at.ticket), job))
                       : run_tester(desk_, current_, id_, group, job);
  }
  spend(lo.tokens, lo.cost);
  if (lo.status == "cancelled") return stopped(agent_, current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), agent_,
                             {{"at", current_}, {"model", lo.tier}, {"attempt", "1"}, {"outcome", lo.status}}));
  desk_.reindex();
  if (!lo.proposal.empty()) {
    // The architect met a frozen api/: its change goes the way of every other one.
    auto c = propose("architect", lo.cause.empty() ? "asked by the architect" : lo.cause, base::join(lo.proposal, "\n"));
    if (c && auto_approve(c->id)) return Step::visit();
    return wait_for_change(c, lo.cause, "the architect's change is not applicable");
  }
  const std::string what = shorten(lo.fix.empty() ? lo.cause : lo.fix, 300);
  bool good = lo.status == "done" || lo.status == "fixed";
  std::string verify, next;
  if (agent_ == "architect") {
    auto now = desk_.schema();
    auto issues = now ? project::check_schema(*now) : std::vector<project::Issue>{};
    good = good && now && !project::has_errors(issues);
    verify = !now ? now.error().message : project::has_errors(issues) ? shorten(issues_text(issues), 300)
                                                                   : "the schema has no errors";
    next = good ? own("review the cards and api/, then karkas approve api ") + current_ : "correct the cards, then karkas approve api " + current_;
  } else {
    auto tr = desk_.tests->all_tests({current_});
    verify = tr ? shorten(tr->text, 300) : tr.error().message;
    if (good && !(tr && tr->ok)) {
      good = false;
      const std::string they = tr && !tr->cut.empty() ? fmt::format("the tests did not end ({}), nobody knows whether the new ones pass", tr->cut) : "the new tests fail";
      next = they + ": give the ticket to the worker when the code is wrong (karkas ticket run " + id_ + " --agent worker --note \"...\"), or correct the test";
    }
  }
  if (good) {
    part_done(what, lo.files);
    done_lines_.push_back({"verify", current_ + ": " + verify, {}, 0});
    if (!next.empty()) done_lines_.push_back({"note", next, {}, 0});
    done_blocks_.push_back(current_);
    answered_[current_] = "done: " + shorten(what, 160);
    answer_fact(current_, lo.status, what);
    if (auto fin = after_done()) return *fin;
    return Step::visit();
  }
  std::vector<project::ResultLine> lines = {{"status", "escalated", {}, 0}};
  if (!lo.cause.empty()) lines.push_back({"cause", lo.cause, {}, 0});
  if (!lo.fix.empty()) lines.push_back({"fix", lo.fix, {}, 0});
  if (!lo.files.empty()) lines.push_back({"files", lo.files, {}, 0});
  lines.push_back({"verify", verify, {}, 0});
  lines.push_back({"note", next.empty() ? fmt::format("the {} of {} did not finish the request", agent_, current_) : next, {}, 0});
  return finish(project::TicketStatus::Escalated, lines);
}

// The orchestrator, or the navigator of a group, says what comes next (11.1, 11.3).
TicketRun::Step TicketRun::decide(const Visit& at) {
  bool orch = current_ == "root";
  if (orch && ++orchestrator_.visits > kMaxRootVisits) {
    desk_.note(id_, fmt::format("the orchestrator decided {} times in one run without an end", kMaxRootVisits));
    return finish(project::TicketStatus::Escalated,
                  {{"status", "escalated", {}, 0},
                   {"note", "the descent did not converge in one run; the earlier descents are in the path view (karkas ticket show " + id_ + " --path --at root)", {}, 0}});
  }
  std::string role = orch ? "orchestrator" : "navigator";
  std::string tier = orch ? desk_.tier_for("orchestrator", "strong", "")
                          : (desk_.navigator_tier.contains(current_) ? desk_.navigator_tier[current_]
                                                                   : desk_.tier_for("navigator", "medium", current_));
  // A cheaper orchestrator whose change or block came back decides again a tier higher (ADR 0029).
  if (orch && orchestrator_.escalate) {
    if (auto up = next_tier(desk_.cfg, tier); !up.empty()) {
      if (!orchestrator_.escalation_said) {
        desk_.note(id_, fmt::format("the orchestrator decides on tier {} from here (was {}): a decision of it came back", up, tier));
        orchestrator_.escalation_said = true;
      }
      tier = up;
    }
  }
  // A decision below the strongest tier gets its change reviewed by the leaves it touches.
  const bool weaker_orchestrator = orch && !next_tier(desk_.cfg, tier).empty();
  AgentSpec spec;
  spec.role = orch ? Role::Orchestrator : Role::Navigator;
  spec.role_name = role;
  spec.block = current_;
  spec.ticket = id_;
  spec.tier = tier;
  spec.system_text = desk_.prompt(role, {{"block", current_}});
  spec.context_text = context_for(desk_, spec.role, current_);
  const auto words = decision_words(at, orch);
  spec.task_text = project::path_view(*at.ticket, current_) + (orch ? likely_blocks(at) : std::string()) + words;
  spec.max_steps = orch ? desk_.cfg.max_steps_orchestrator : desk_.cfg.max_steps_navigator;
  spec.max_tokens = desk_.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk_.cfg.run_timeout_s);
  auto cbs = callbacks(desk_, id_, &answered_);
  cbs.plans = orch && !bug_;
  cbs.limit = limit_;
  if (orch && !agent_.empty()) cbs.unfit = [this](const std::string& block) { return unfit(block); };
  if (orch && !limit_.empty()) {
    cbs.check_change = [this, base = cbs.check_change](const std::string& diff) -> std::string {
      if (auto out = outside_limit(diff); !out.empty()) {
        return fmt::format("the human limited this ticket to {}, the cards of {} are outside; do it inside, or escalate and name what "
                           "must change there",
                           limit_text_, out);
      }
      return base ? base(diff) : std::string();
    };
  }
  cbs.analyzer = desk_.analyzer;
  const auto host = schema_tools(*desk_.idx, spec.role, current_, std::move(cbs));
  auto res = desk_.run(spec, *host);
  spend(res.tokens, res.cost);
  if (res.outcome == "cancelled") return stopped(role, current_);
  auto in = json::parse(res.terminal_input.empty() ? "{}" : res.terminal_input, nullptr, false);
  int level = project::trail_level(current_);
  if (res.terminal_tool == "dispatch") return dispatched(in, role, level);
  if (orch && res.terminal_tool == "propose_change") return change_proposed(at, in, weaker_orchestrator);
  if (orch && res.terminal_tool == "close") return closed_by_orchestrator(in);
  if (orch && res.terminal_tool == "escalate") {
    auto note = sget(in, "note");
    desk_.trail(id_, level_entry(0, role, {{"at", "root"}, {"outcome", "escalated"}, {"why", shorten(note, 160)}}));
    return finish(project::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"note", note, {}, 0}});
  }
  if (!orch && res.terminal_tool == "report") return not_in_group(at, in, level);
  // No decision: stronger model for this level, then the human (11.3).
  if (!orch) {
    auto nt = next_tier(desk_.cfg, tier);
    if (!nt.empty() && desk_.cfg.tier(nt) != nullptr) {
      desk_.navigator_tier[current_] = nt;
      return Step::visit();
    }
  }
  desk_.note(id_, fmt::format("{} at {} gave no decision ({})", role, current_, res.outcome));
  return finish(project::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"note", role + " failed: " + res.outcome + " " + res.error, {}, 0}});
}

// What the decision is asked for, with everything this run and the last one say about it.
std::string TicketRun::decision_words(const Visit& at, bool orch) {
  std::string words;
  if (!orch) {
    words = "\nDecide: dispatch to a child or report not_here.";
  } else if (!done_blocks_.empty()) {
    words = fmt::format("\nFinished in this run: {}. Decide: dispatch the next block that still has to change for "
                        "this ticket, or close with verdict done when the whole request is in place (escalate if "
                        "only a human can go on).",
                        base::join(done_blocks_, ", "));
  } else {
    words = "\nDecide: dispatch, propose_change, escalate or close.";
  }
  if (orch) words += since_last_result(*at.ticket) + agreed_scope() + news_for_orchestrator();
  if (!answered_.empty()) {
    words += "\nAlready answered in this run (do not send them the ticket again):";
    for (const auto& [blk, why] : answered_) words += "\n- " + blk + ": " + why;
  }
  if (orch && !limit_.empty()) {
    words += fmt::format("\nThe human limited this ticket to {} and the blocks inside: dispatch only those, and a change may touch "
                         "only their cards (and add blocks inside them); escalate when the request needs a block outside, and name it.",
                         limit_text_);
  }
  if (orch && !agent_.empty()) words += named_agent_words();
  return words;
}

// Is the last result still about the project as it is? Its advice ("a human adds X")
// may be done already: the state fingerprint tells.
std::string TicketRun::since_last_result(const project::Ticket& ticket) {
  if (orchestrator_.visits != 1 || ticket.result.empty()) return {};
  std::string words;
  std::string last_state;
  for (const auto& r : ticket.result) {
    if (r.key == "status") last_state.clear();
    if (r.key == "state") last_state = r.text;
  }
  if (last_state.empty()) {
    words += "\nThe last result comes from an older run without a state fingerprint: check the current status of "
             "the blocks it names before you act on its advice.";
  } else if (last_state != desk_.state_hash()) {
    words += own("\nThe cards or api/ changed since the last result: its advice may be done or outdated; check the "
                 "current status of the blocks it names before you act on it.");
  } else {
    words += own("\nNothing changed in the cards or api/ since the last result.");
  }
  if (force_) {
    words += "\nThe human ran this ticket again on purpose (--force): the last result's conclusion did not convince "
             "them. Check the current status yourself before you repeat it.";
  }
  return words;
}

// The agreed scope of a feature: the approved changes of this ticket, their reasons and
// blocks. A worker's "other blocks need X" is checked against it, not taken as an order.
std::string TicketRun::agreed_scope() {
  auto cs = desk_.changes.list();
  if (!cs) return {};
  std::string scope;
  for (const auto& c : *cs) {
    if (c.status.value != "approved") continue;
    auto from = base::split_ws(c.from.value);
    if (std::find(from.begin(), from.end(), id_) == from.end()) continue;
    std::vector<std::string> blocks;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ")) blocks.push_back(std::string(base::trim(std::string_view(d.text).substr(7))));
    }
    scope += fmt::format("\n- {} ({}): {}", c.id, base::join(blocks, ", "), shorten(c.reason.value, 200));
  }
  if (scope.empty()) return {};
  return "\nApproved changes of this ticket (the agreed scope; a block outside it needs a reason in the ticket, "
         "not only a worker's guess):" +
         scope;
}

// What the blocks, the behaviour test and the full build said since the orchestrator's last decision; each said once.
std::string TicketRun::news_for_orchestrator() {
  std::string words;
  if (!done_blocks_.empty()) ask_skeletons();
  if (!asked_.empty()) {
    words += "\nThe request does not work yet, say the blocks done in this run; still asked of other blocks:\n- " + asked_text("\n- ") +
             "\nDispatch them (a block done before may be sent again for this; its worker reads what is asked), or close when it is "
             "in place already or the request does not need it.";
  }
  if (!plan_.steps.empty()) {
    words += "\nPlanned and not sent yet: " + plan_text(plan_.steps) + " (a new dispatch replaces the plan; list them in next to keep them).";
  }
  if (!behavior_.failure.empty() && behavior_.failure.starts_with("The behaviour test is in doubt")) {
    words += "\n" + behavior_.failure +
             "\nClose with verdict done when the facts show the request is in place, or escalate for a human to check "
             "the test.";
    behavior_.failure.clear();
  }
  if (!behavior_.failure.empty()) {
    words += "\n" + behavior_.failure +
             "\nDispatch the block whose code must change — a block done in this run may get it once more, with the test's "
             "output as its task (the test stays as it is; its worker can run it with test()) — or escalate when the test is "
             "what is wrong.";
    behavior_.failure.clear();
  }
  if (!behavior_.passed.empty()) {
    words += "\n" + behavior_.passed + " Close the ticket when the whole request is in place.";
    behavior_.passed.clear();
  }
  if (!full_build_.failure.empty()) {
    words += "\n" + full_build_.failure +
             "\nDispatch the block whose files must change (a block done in this run may get it once more; its worker "
             "gets these errors as its task), or escalate when no block's code can fix them.";
    full_build_.failure.clear();
  }
  if (behavior_.fixes > 0 && behavior_.failure.empty() && !behavior_.retask.empty()) {
    words += fmt::format("\nThe behaviour test still fails: {} more send(s) to fix it, each with a stronger model and the "
                         "test's output. Put the cause you see into why (the file, the condition, what to change): the worker "
                         "reads only its block.",
                         behavior_.fixes);
  }
  if (!orchestrator_.gaps.empty()) {
    words += "\nThe blocks of your change found gaps; it was set aside. Propose it again with them closed:\n- " + orchestrator_.gaps;
    orchestrator_.gaps.clear();
  }
  return words;
}

// The blocks the code index finds for the words of the ticket (ADR 0028): on a big imported project
// the orchestrator otherwise viewed whole groups to find the place (Endless Sky: 157K characters).
// A ticket the human limited names its place: those blocks are shown.
std::string TicketRun::likely_blocks(const Visit& at) {
  if (orchestrator_.visits != 1 || !done_blocks_.empty()) return {};
  if (!limit_.empty()) return selection_text(*at.s, limit_);
  const auto answer = by_guarantees(*at.ticket);
  if (!found_.empty()) return answer;
  std::lock_guard lk(desk_.mu);
  auto found = analysis::Views(*desk_.idx).locate(at.ticket->symptom.set ? at.ticket->symptom.value : at.ticket->task.value, kLikelyBlocks);
  if (!found.starts_with("@locate")) return answer;
  return answer + "\n--- blocks the code index finds for the words of the ticket (a hint, not a decision)\n" + found.substr(found.find('\n') + 1);
}

// What the guarantees of the parts answer (docs/adr/0095). The request in the words of the project stays in the ticket: a run of
// the same text takes it again, and a human may correct it there.
std::string TicketRun::by_guarantees(const project::Ticket& ticket) {
  if (!finds_first(desk_)) return {};
  FindingOptions o{.text = request_of(ticket), .bug = bug_, .ticket = id_};
  for (const auto& f : ticket.facts) o.text += "\n" + f.text;
  const auto line = fmt::format("formula {} ", base::xxh3_hex(o.text).substr(0, 8));
  for (const auto& e : ticket.trail) {
    if (e.type == project::TrailEntry::Type::Fact && e.text.starts_with(line)) o.formula = e.text.substr(line.size());
  }
  auto f = find(desk_, o);
  if (!f && !o.formula.empty()) {  // its words are gone from the dictionary
    o.formula.clear();
    f = find(desk_, o);
  }
  if (!f) {
    desk_.note(id_, "no search by guarantees: " + shorten(f.error().message, 200));
    return {};
  }
  spend(f->tokens, f->cost);
  found_ = f->of_block;
  if (o.formula.empty()) {
    project::TrailEntry said;
    said.type = project::TrailEntry::Type::Note;
    said.text = "the request in the words of the project, for the search by guarantees";
    desk_.trail(id_, said, std::vector<std::string>{line + f->formula});
  }
  return "\n--- what the guarantees of the parts answer: block:part, how well, the claims (a hint, not a decision)\n" + f->text;
}

std::string TicketRun::named_agent_words() const {
  std::string words = agent_ == "worker"
                          ? "\nThe human asked for the worker by name: dispatch the block with code (never a group) whose worker takes the request."
                      : agent_ == "tester"
                          ? "\nThe human asked for the tester by name: dispatch the leaf whose tests the request is about (a group for the "
                            "integration tests of its blocks). Its tester takes the request and changes tests only."
                          : own("\nThe human asked for the architect by name: dispatch the group (or the leaf) whose design the request is about. "
                                "Its architect changes the cards and the api/ inside it and writes no code.");
  words += fmt::format(" Put into why what the request means there{}. The ticket ends when the {} is done.",
                       bug_ ? "" : "; more blocks go into next", agent_);
  return words;
}

// Why the agent the human named cannot take its request at this block ("" when it can).
std::string TicketRun::unfit(const std::string& block) {
  auto s = desk_.schema();
  const auto* b = s ? s->find(block) : nullptr;
  if (b == nullptr) return {};
  const bool group = b->kind == project::BlockKind::Group;
  if (agent_ == "worker" && group) return fmt::format("the human asked for the worker: {} is a group, name a block with code inside it", block);
  if (agent_ == "architect" && (b->external() || b->kind == project::BlockKind::Entry)) {
    return fmt::format("the human asked for the architect: {} is {}, its card is changed with propose_change", block,
                       b->external() ? "imported" : "the entry block");
  }
  if (agent_ == "tester" && b->kind == project::BlockKind::Entry && !b->external()) {
    return fmt::format("the human asked for the tester: the entry block {} has no contract tests, name a leaf or a group", block);
  }
  if (agent_ == "tester" && b->external() && (group || desk_.cfg.test_dir.empty())) {
    return fmt::format("the human asked for the tester: {} is imported, {}", block,
                       group ? "name a block with code inside it" : "and [test] dir of karkas.toml names no folder for its tests");
  }
  return {};
}

// The block picked: the descent goes there, along a plan when the orchestrator made one.
TicketRun::Step TicketRun::dispatched(json& in, const std::string& role, int level) {
  const bool orch = current_ == "root";
  std::string pick = sget(in, "block");
  std::vector<project::Attr> attrs = {{"at", current_},
                                   {"suspect", base::join(sarr(in, "suspect"), ",")},
                                   {"ruled_out", base::join(sarr(in, "ruled_out"), ",")},
                                   {"pick", pick},
                                   {"difficulty", sget(in, "difficulty")},
                                   {"why", shorten(sget(in, "why"), 160)}};
  if (orch) {
    // A new decision of the orchestrator replaces any plan; `next` makes the new one.
    plan_.steps = bug_ ? std::deque<TicketPlan::Step>{} : read_plan(in);
    if (!plan_.steps.empty()) {
      plan_.steps.push_front({pick, sget(in, "difficulty"), sget(in, "why")});
      plan_.steps = in_order(std::move(plan_.steps));
      if (plan_.steps.front().block != pick) {
        pick = plan_.steps.front().block;
        for (auto& a : attrs) {
          if (a.key == "pick") a.value = pick;
          if (a.key == "difficulty") a.value = plan_.steps.front().difficulty;
          if (a.key == "why") a.value = shorten(plan_.steps.front().why, 160);
        }
        in["difficulty"] = plan_.steps.front().difficulty;
        in["why"] = plan_.steps.front().why;
      }
      plan_.steps.pop_front();
    }
    plan_.going = !plan_.steps.empty();
    plan_.why = sget(in, "why");
    plan_.no = 1;
    plan_.total = 1 + static_cast<int>(plan_.steps.size());
    if (plan_.going) {
      attrs.push_back({"plan", fmt::format("1/{}", plan_.total)});
      attrs.push_back({"then", base::join([&] {
                         std::vector<std::string> names;
                         for (const auto& st : plan_.steps) names.push_back(st.block);
                         return names;
                       }(),
                                          ",")});
    }
  }
  desk_.trail(id_, level_entry(level, role, attrs), sarr(in, "new_facts"));
  desk_.say(fmt::format("{} {} -> {}", role, current_, pick));
  // Team mode (docs/adr/0065): a block a member owns is theirs to change; the ticket goes to them with its
  // path and facts, and waits as delegated.
  if (auto team = project::load_team(desk_.root); team && team->has_value()) {
    if (const auto* a = (*team)->assignment_of(pick)) {
      desk_.trail(id_, level_entry(level + 1, "delegate", {{"at", a->block}, {"to", a->member}, {"pick", pick}}));
      desk_.say(fmt::format("{}: delegated to {} ({})", id_, a->member, a->block));
      return finish(project::TicketStatus::Delegated,
                    {{"status", "delegated", {}, 0},
                     {"note", fmt::format("{} belongs to {}: karkas team update {} --to <their workspace> gives them the ticket", a->block, a->member, a->member), {}, 0}});
    }
  }
  difficulty_ = sget(in, "difficulty");
  current_ = pick;
  return Step::visit();
}

TicketRun::Step TicketRun::change_proposed(const Visit& at, const json& in, bool weaker_orchestrator) {
  // The same checks as a worker's proposal (the tool already refused a bad diff).
  auto c = shop::propose_change(desk_.root, "orchestrator " + id_, shorten(sget(in, "reason"), 200), sget(in, "diff"));
  if (!c) {
    desk_.note(id_, "orchestrator proposal refused: " + c.error().message);
    return finish(project::TicketStatus::Escalated,
                  {{"status", "escalated", {}, 0}, {"note", "the orchestrator's change is not applicable: " + c.error().message, {}, 0}});
  }
  desk_.trail(id_, level_entry(0, "orchestrator", {{"at", "root"}, {"outcome", "change"}, {"why", shorten("proposed " + c->id, 160)}}));
  // A note that names a fn the change does not declare: the Sonnet orchestrator of Endless Sky's C2
  // wrote "fn ships_destroyed() -> int64_t" into a note only, and the panel's worker had to ask for
  // the fn and call lines. Found here without a model; the change goes back once (ADR 0029).
  if (!orchestrator_.linted) {
    orchestrator_.linted = true;
    if (auto gaps = fns_only_in_notes(*c, *at.s); !gaps.empty()) {
      (void)desk_.changes.set_status(c->id, "rejected");
      desk_.note(id_, c->id + " set aside: " + shorten(base::join(gaps, "; "), 400));
      orchestrator_.gaps = base::join(gaps, "\n- ");
      orchestrator_.escalate = true;
      return Step::visit();  // back to the orchestrator, which amends the change
    }
  }
  // review_changes: the leaves the change touches say whether their card is enough, before
  // anyone approves it — cheaper than a second change after a worker finds the gap. On by itself
  // when a cheaper tier than the strongest decided (ADR 0029).
  if ((desk_.cfg.review_changes || weaker_orchestrator) && !orchestrator_.reviewed) {
    orchestrator_.reviewed = true;
    if (leaves_find_gaps(at, *c)) return Step::visit();  // back to the orchestrator, which amends the change
  }
  auto steps = bug_ ? std::deque<TicketPlan::Step>{} : read_plan(in);
  if (auto_approve(c->id)) {
    if (!steps.empty()) {
      plan_.steps = in_order(std::move(steps));
      plan_.going = true;
      plan_.no = 0;
      plan_.total = static_cast<int>(plan_.steps.size());
      start_step();
    }
    return Step::visit();
  }
  if (!steps.empty()) {
    // Kept for the run after the approval, which goes on with it.
    json pj = {{"change", c->id}, {"next", json::array()}};
    for (const auto& st : steps) pj["next"].push_back({{"block", st.block}, {"difficulty", st.difficulty}, {"why", st.why}});
    (void)base::write_file(plan_file(), pj.dump(2) + "\n");
    desk_.note(id_, "planned after the approval of " + c->id + ": " + plan_text(steps));
  }
  return finish(project::TicketStatus::Escalated,
                {{"status", "waiting", {}, 0}, {"note", c->id + " needs human approval (karkas approve " + c->id + ")", {}, 0}});
}

// Each leaf whose card the change touches is asked whether the card is enough now; with gaps the change is set aside.
bool TicketRun::leaves_find_gaps(const Visit& at, const project::Change& c) {
  std::map<std::string, std::vector<std::string>> lines_of;
  std::string block;
  for (const auto& d : c.diff) {
    if (d.text.starts_with("@block ")) {
      block = d.op == '~' ? std::string(base::trim(std::string_view(d.text).substr(7))) : std::string();
      continue;
    }
    if (!block.empty()) lines_of[block].push_back(std::string(1, d.op) + " " + d.text);
  }
  std::vector<std::string> gaps;
  for (const auto& [blk, lines] : lines_of) {
    const auto* lb = at.s->find(blk);
    if (lb == nullptr || lb->kind != project::BlockKind::Leaf || lb->external()) continue;
    auto q = fmt::format("The ticket: {}\nThe change of your card:\n{}\nIs this card enough for your block's part of the "
                         "ticket (the declarations your code and tests will need)? Answer \"yes\", or name the card line "
                         "that is missing.",
                         shorten(request_of(*at.ticket), 400), base::join(lines, "\n"));
    auto a = ask(desk_, blk, q, id_);
    if (!base::to_lower(std::string(base::trim(a))).starts_with("yes")) gaps.push_back(blk + ": " + shorten(a, 300));
  }
  if (gaps.empty()) return false;
  (void)desk_.changes.set_status(c.id, "rejected");
  desk_.note(id_, c.id + " set aside after its blocks reviewed it: " + shorten(base::join(gaps, "; "), 400));
  orchestrator_.gaps = base::join(gaps, "\n- ");
  orchestrator_.escalate = true;
  return true;
}

TicketRun::Step TicketRun::closed_by_orchestrator(const json& in) {
  desk_.trail(id_, level_entry(0, "orchestrator", {{"at", "root"}, {"outcome", "closed"}, {"why", shorten(sget(in, "note"), 160)}}));
  std::vector<project::ResultLine> lines = {{"status", sget(in, "verdict"), {}, 0},
                                         {"note", sget(in, "note").empty() ? "closed by the orchestrator" : sget(in, "note"), {}, 0}};
  // "Done" is checked; not a bug, a duplicate or a refusal says nothing about the code.
  if (sget(in, "verdict") != "done" && done_blocks_.empty()) return finish(project::TicketStatus::Closed, std::move(lines));
  return close(std::move(lines), agent_.empty() && build::build_ask(request_) != build::BuildAsk::No);
}

// A navigator found nothing in its group: up the tree.
TicketRun::Step TicketRun::not_in_group(const Visit& at, const json& in, int level) {
  desk_.trail(id_, level_entry(level, "navigator", {{"at", current_}, {"outcome", "not_here"}, {"why", shorten(sget(in, "cause"), 160)}}));
  answered_[current_] = "not_here: " + shorten(sget(in, "cause"), 160);
  std::string up = at.b->parent.empty() ? "root" : at.b->parent;
  if (++not_here_[up] >= 2) {
    // Twice not_here on one level: go one more level up with a stronger navigator (11.3).
    auto nt = next_tier(desk_.cfg, desk_.navigator_tier.contains(up) ? desk_.navigator_tier[up] : desk_.tier_for("navigator", "medium", up));
    if (!nt.empty()) desk_.navigator_tier[up] = nt;
    not_here_[up] = 0;
    up = up == "root" ? "root" : (at.s->find(up) != nullptr && !at.s->find(up)->parent.empty() ? at.s->find(up)->parent : "root");
  }
  current_ = up;
  return Step::visit();
}

}  // namespace kk::agents
