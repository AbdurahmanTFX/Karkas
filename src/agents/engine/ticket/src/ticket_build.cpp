#include "ticket_run.hpp"

#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/designer.hpp"
#include "kk/agents/router.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/whole.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/edit/api_edit.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

// The project is built and tested as it is, before any agent (docs/adr/0085).
TicketRun::Ended TicketRun::check_before() {
  if (!whole_) return std::nullopt;
  desk_.say(id_ + ": the project is built and tested as it is, before any agent");
  auto run = desk_.tests->check_project();
  if (run && !run->build_ok && run->cut.empty()) {
    if (auto api = edit::write_missing_api(cards_, limit_)) {
      for (const auto& f : api->written) desk_.note(id_, "Karkas wrote " + f + " from the card: its block had code and no header");
      missing_headers_ = api->left;
      if (!api->written.empty()) run = desk_.tests->check_project();
    }
  }
  if (base::cancel_requested()) return stopped("", current_);
  if (run) {
    leave_out_own_tests(*run);
    before_ = build::baseline_of(*run);
    first_ = std::move(*run);
    desk_.reindex();
    before_.pages = page_faults(desk_);
    if (!before_.cut.empty()) {
      desk_.note(id_, fmt::format("before the work: the {} not finished ({}): what fails after it counts as new", first_.build_ok ? "tests were" : "build was", before_.cut));
    } else if (!before_.ok) {
      desk_.note(id_, before_.broken.empty() ? (before_.build_ok ? "before the work: the project builds, some tests fail" : "before the work: the project does not build")
                                          : fmt::format("before the work these blocks did not build: {}", base::join(first_.broken, ", ")));
    }
  } else {
    desk_.note(id_, "the project could not be checked before the work: " + shorten(run.error().message, 300));
  }
  return std::nullopt;
}

// A ticket that asks for the build of a project that does not build, or whose code leaves out calls of its cards: no
// orchestrator picks a block for it, one agent gets all of it (docs/adr/0085).
TicketRun::Ended TicketRun::build_asked() {
  const auto ask = agent_.empty() ? build::build_ask(request_) : build::BuildAsk::No;
  if (ask == build::BuildAsk::No || !before_.known || plan_.going) return std::nullopt;
  auto v = judge(desk_, first_, before_, limit_, {}, {}, true);
  if (v.open.empty()) return std::nullopt;
  desk_.note(id_, "the ticket asks for the build: one agent repairs all blocks, no orchestrator");
  if (auto end = repair(v, true, "The ticket asks for a project that builds:")) return *end;
  const bool built = v.open.empty();
  if (built && ask == build::BuildAsk::Also) {
    before_ = build::baseline_of(v.run);
    before_.pages = page_faults(desk_);
    desk_.note(id_, "the whole project builds now; the rest of the request goes to the orchestrator");
    current_ = limit_.size() == 1 ? limit_.front() : "root";
  } else {
    std::vector<project::ResultLine> lines = {{"status", built ? "fixed" : "escalated", {}, 0}};
    for (std::size_t i = 0; i < v.before.size() && i < 8; ++i) lines.push_back({"note", v.before[i], {}, 0});
    if (built) {
      lines.push_back({"verify", "the whole project: " + shorten(v.run.text, 300), {}, 0});
    } else {
      lines.push_back({"cause", "the build is not whole, this is left: " + shorten(base::join(v.open, "; "), 1200), {}, 0});
    }
    return finish(built ? project::TicketStatus::Closed : project::TicketStatus::Escalated, std::move(lines));
  }
  return std::nullopt;
}

// What this block uses does not build: its worker could neither compile nor check its part, and three stronger models
// after it neither. The build comes first (docs/adr/0085).
TicketRun::Ended TicketRun::build_in_the_way(const project::Schema& s) {
  if (!before_.known || before_.broken.empty() || repairs_ != 0) return std::nullopt;
  const auto uses = build::uses_of(s, current_);
  std::vector<std::string> in_way;
  for (const auto& x : before_.broken) {
    if (x != current_ && uses.contains(x) && project::in_scope(limit_, x)) in_way.push_back(x);
  }
  if (in_way.empty()) return std::nullopt;
  desk_.note(id_, fmt::format("{} uses {}, which did not build before the ticket: the build is repaired first", current_, base::join(in_way, ", ")));
  const auto next = current_;
  auto v = judge(desk_, first_, before_, limit_, {}, {}, false);
  if (auto end = repair(v, false, fmt::format("The ticket is about {}, which cannot be built or tested before the blocks it uses build:", next))) {
    return *end;
  }
  if (!v.open.empty()) {
    return finish(project::TicketStatus::Escalated,
                  {{"status", "escalated", {}, 0},
                   {"cause", fmt::format("the blocks {} uses do not build, this is left: {}", next, shorten(base::join(v.open, "; "), 1200)), {}, 0}});
  }
  before_ = build::baseline_of(v.run);
  before_.pages = page_faults(desk_);
  current_ = next;
  return std::nullopt;
}

// One agent makes the project whole (docs/adr/0085): it works on all blocks at once, the program checks after each
// session, a session without progress goes to a stronger model. Sets `v` to what the last check says; returns the
// ticket when it ends here (stopped, or a card change waits for a human).
TicketRun::Ended TicketRun::repair(Verdict& v, bool build_ticket, const std::string& why) {
  desk_.set_status(id_, project::TicketStatus::Fixing);
  std::string tier = desk_.tier_for("repair", desk_.tier_for("worker", "medium"));
  std::string history;
  // First what needs no model (docs/adr/0088); a ticket the human limited to blocks keeps the others as they are.
  for (int n = 0; n < 3 && limit_.empty() && !v.open.empty(); ++n) {
    auto now = desk_.schema();
    if (!now) break;
    const auto fixed = build::fix_simple(*now, v.run);
    if (fixed.empty()) break;
    const auto what = base::join(fixed, "; ");
    desk_.note(id_, "repaired without a model: " + shorten(what, 400));
    desk_.say(fmt::format("{}: repaired without a model: {}", id_, shorten(what, 200)));
    done_lines_.push_back({"fix", "program: " + shorten(what, 400), {}, 0});
    auto run = desk_.tests->check_project();
    desk_.reindex();
    if (base::cancel_requested()) return stopped("repair", "root");
    if (!run) {
      v.open = {"the project could not be checked: " + run.error().message};
      break;
    }
    v = judge(desk_, *run, before_, limit_, changed_blocks(), api_changed_, build_ticket);
  }
  for (int n = 0; n < 3 && repairs_ < kMaxRepairs && !v.open.empty(); ++n) {
    if (base::cancel_requested()) return stopped("repair", "root");
    if (record_.began()) keep_as_they_are(limit_);  // what it changes now belongs to the repair of the bug
    ++repairs_;
    desk_.say(fmt::format("{}: repair {}: {} thing(s) to fix in {} block(s), tier {}", id_, repairs_, v.open.size(), v.run.broken.size(), tier));
    auto lo = run_repair(desk_, id_, v, limit_, tier, repairs_, why, missing_headers_, history, approve_now("root"), record_.tests());
    spend(lo.tokens, lo.cost);
    if (record_.began()) written_by(tier);
    if (lo.status == "cancelled") return stopped("repair", "root");
    desk_.trail(id_, level_entry(0, "repair", {{"at", "root"}, {"model", tier}, {"attempt", std::to_string(repairs_)}, {"outcome", lo.status}}));
    const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
    if (!lo.files.empty()) {
      done_lines_.push_back({"fix", "repair: " + (said.empty() ? lo.status : said), {}, 0});
      done_lines_.push_back({"files", "repair: " + lo.files, {}, 0});
    }
    if (!said.empty()) answer_fact("repair", lo.status, said);
    for (const auto& b : base::split(lo.api, ',')) {
      if (!base::trim(b).empty()) api_changed_.emplace(base::trim(b));
    }
    if (!lo.proposal.empty()) {
      auto c = propose("repair", lo.cause.empty() ? "asked by the repair of the build" : lo.cause, base::join(lo.proposal, "\n"));
      if (!c || !auto_approve(c->id)) {
        return wait_for_change(c, lo.cause, "the change of the cards is not applicable");
      }
    }
    const auto was = v.all();
    auto run = desk_.tests->check_project();
    desk_.reindex();
    if (base::cancel_requested()) return stopped("repair", "root");
    if (!run) {
      v.open = {"the project could not be checked: " + run.error().message};
      break;
    }
    v = judge(desk_, *run, before_, limit_, changed_blocks(), api_changed_, build_ticket);
    if (v.open.empty()) break;
    if (lo.status == "unavailable") {
      v.open.push_back("the repair agent did not answer: " + shorten(lo.cause, 400));
      break;
    }
    const bool progress = build::made_progress(was, v.all());
    history += fmt::format("session {} ({}): {} - {}; files: {}\n", repairs_, tier, lo.status, shorten(said, 400), lo.files.empty() ? "none" : lo.files);
    if (progress) continue;
    auto up = next_tier(desk_.cfg, tier);
    if (up.empty() || desk_.cfg.tier(up) == nullptr) break;
    desk_.say(fmt::format("{}: the repair made no progress, {} -> {}", id_, tier, up));
    tier = up;
  }
  current_ = "root";
  return std::nullopt;
}

// The end of a ticket whose work is done. The repair of a bug is tried by another agent first (docs/adr/0100): when it breaks, the ticket
// goes on. It closes only when the whole project builds, nothing that was whole before fails, and the blocks it changed make the calls of
// their cards. What is left goes to the repair agent once.
// Then the designer looks at the program (docs/adr/0093): a ticket that changed blocks, not given to another agent by the human.
// What it finds is fixed, and the project is checked again before the ticket closes.
TicketRun::Step TicketRun::close(std::vector<project::ResultLine> lines, bool build_ticket) {
  bool looked = !desk_.cfg.designer_on || !(agent_.empty() || agent_ == "worker") || done_blocks_.empty();
  std::vector<project::ResultLine> checked;  // what the last check of the whole project said
  for (;;) {
    if (auto step = try_to_break(lines); !step.goes_on()) return step;
    checked.clear();
    if (whole_ && before_.known) {
      if (auto end = check_whole(lines, checked, build_ticket)) return *end;
      if (const auto now = desk_.schema(); testers_ && now && !untried(*now).empty()) continue;  // the repair agent changed the repair
    }
    if (looked) break;
    looked = true;
    auto check = [&]() -> std::string {
      if (!whole_ || !before_.known) return {};
      auto run = desk_.tests->check_project();
      desk_.reindex();
      if (!run) return "the project could not be checked: " + run.error().message;
      return base::join(judge(desk_, *run, before_, limit_, changed_blocks(), api_changed_, build_ticket).open, "; ");
    };
    auto d = design_rounds(desk_, id_, request_, limit_, check, approve_now("root"));
    spend(d.tokens, d.cost);
    lines.insert(lines.end(), d.lines.begin(), d.lines.end());
    if (d.cancelled) return stopped("designer", "root");
    if (!d.fixed) break;
    // It looked at what this changed itself, and the tests of who tried the repair run again in the check.
    if (const auto now = desk_.schema(); now && record_.began()) record_.stands(record_.changes(*now));
  }
  lines.insert(lines.end(), checked.begin(), checked.end());
  return finish(project::TicketStatus::Closed, std::move(lines));
}

// The check of the whole project before a ticket closes, with one repair of what is left. `checked` gets what it says of a
// whole project; the ticket when it ends here: stopped, or escalated with `lines` and what is still left.
TicketRun::Ended TicketRun::check_whole(std::vector<project::ResultLine>& lines, std::vector<project::ResultLine>& checked, bool build_ticket) {
  desk_.set_status(id_, project::TicketStatus::Verifying);
  auto run = desk_.tests->check_project();
  desk_.reindex();
  if (base::cancel_requested()) return stopped("", "root");
  Verdict v;
  if (run) {
    v = judge(desk_, *run, before_, limit_, changed_blocks(), api_changed_, build_ticket);
  } else {
    v.open = {"the project could not be checked: " + run.error().message};
  }
  if (run && !v.open.empty()) {
    desk_.note(id_, "not closed yet: " + shorten(base::join(v.open, "; "), 400));
    if (auto end = repair(v, build_ticket, "The blocks of this ticket are done and the ticket waits for the whole project:")) return *end;
  }
  for (std::size_t i = 0; i < v.before.size() && i < 8; ++i) checked.push_back({"note", v.before[i], {}, 0});
  if (v.open.empty() && v.unchecked.empty()) {
    checked.push_back({"verify", "the whole project: " + shorten(v.run.text, 300), {}, 0});
    return std::nullopt;
  }
  lines.insert(lines.end(), checked.begin(), checked.end());
  for (auto& l : lines) {
    if (l.key == "status") l.text = "escalated";
  }
  if (v.open.empty()) {
    lines.push_back({"cause", "not checked: " + v.unchecked, {}, 0});
    lines.push_back({"note", "the work is in place, and nobody knows whether something fails now: " + shorten(v.run.text, 600), {}, 0});
  } else {
    lines.push_back({"cause", "not closed, this is left: " + shorten(base::join(v.open, "; "), 1200), {}, 0});
  }
  return finish(project::TicketStatus::Escalated, std::move(lines));
}

// One agent does the ticket over all its blocks (docs/adr/0092): no orchestrator, no session per block. Returns the ticket when it
// ends here; nothing when the agent could not do it, and the orchestrator takes over with what it said.
TicketRun::Ended TicketRun::by_one(const std::vector<std::string>& blocks, std::string tier, const std::string& plan_words) {
  one_tried_ = true;
  desk_.set_status(id_, project::TicketStatus::Fixing);
  if (bug_) keep_as_they_are(blocks);
  std::string history;
  const std::string what = (bug_ ? "Find and fix the cause of the bug in the ticket. First add a test that reproduces it.\n" : "Do what the ticket asks for, in every block it touches.\n") +
                           request_ + (plan_words.empty() ? "" : "\nThe plan:\n" + plan_words);
  // A repair that broke comes back here with what broke it (docs/adr/0100), a tier higher; so it does from the last run.
  const auto goes_back = [&](Step step) -> Ended {
    if (step.ends()) return step.text();
    current_ = "root";
    if (const auto up = stronger_author(done_blocks_.empty() ? "root" : done_blocks_.front()); !up.empty()) tier = up;
    return std::nullopt;
  };
  for (int n = 1; n <= 4 + tries_.breaks; ++n) {
    if (base::cancel_requested()) return stopped("builder", "root");
    desk_.say(fmt::format("{}: one agent for {}, session {}, tier {}", id_, blocks.empty() ? std::string("the whole project") : base::join(blocks, ", "), n, tier));
    const auto found = record_.how();
    auto lo = run_builder(desk_, id_, found.empty() ? what : found, blocks, tier, n, history, false, approve_now("root"), record_.tests());
    spend(lo.tokens, lo.cost);
    written_by(lo.tier);
    if (lo.status == "cancelled") return stopped("builder", "root");
    desk_.trail(id_, level_entry(0, "builder", {{"at", "root"}, {"model", tier}, {"attempt", std::to_string(n)}, {"outcome", lo.status}}));
    desk_.reindex();
    const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
    if (!lo.files.empty()) {
      done_lines_.push_back({"files", "builder: " + lo.files, {}, 0});
      if (auto now = desk_.schema()) {
        for (const auto& b : now->blocks) {
          const auto wrote = [&](const std::string& f) { return base::trim(f).starts_with(b.dir + "/"); };
          const auto files = base::split(lo.files, ',');
          if (!b.has_code() || std::none_of(files.begin(), files.end(), wrote)) continue;
          if (std::find(done_blocks_.begin(), done_blocks_.end(), b.id) == done_blocks_.end()) done_blocks_.push_back(b.id);
        }
      }
    }
    if (!said.empty()) answer_fact("builder", lo.status, said);
    if (!lo.proposal.empty()) {
      auto c = propose("builder", lo.cause.empty() ? "asked by the builder" : lo.cause, base::join(lo.proposal, "\n"));
      if (c && auto_approve(c->id)) {
        history += fmt::format("session {}: asked for {}, which is approved: the cards read so now\n", n, c->id);
        continue;
      }
      return wait_for_change(c, lo.cause, "the change of the cards is not applicable");
    }
    if (lo.status == "unavailable") {
      return finish(project::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"cause", "no agent answered: " + shorten(lo.cause, 400), {}, 0}});
    }
    if (lo.status == "needs_tester" && !found.empty() && !record_.looks().empty()) {
      if (auto end = goes_back(test_in_doubt("the builder", lo))) return end;
      continue;
    }
    if (lo.status == "done" || lo.status == "fixed") {
      if (desk_.cfg.done_needs_change && done_blocks_.empty()) {
        desk_.note(id_, "one agent reported " + lo.status + " but changed no file: the orchestrator decides");
        return std::nullopt;
      }
      done_lines_.push_back({"fix", "builder: " + said, {}, 0});
      if (auto now = desk_.schema()) {
        for (const auto& b : done_blocks_) {  // the history of the cards (3.10); a shared card takes none (E08)
          const auto* card = now->find(b);
          if (card == nullptr || (card->kind != project::BlockKind::Leaf && card->kind != project::BlockKind::Entry)) continue;
          if (auto own = project::load_block_file(now->block_dir(b) / "block.ksl", b)) {
            own->add_hist(id_, shorten(lo.cause.empty() ? lo.fix : lo.cause + " -> " + lo.fix, 120));
            (void)base::write_file(now->block_dir(b) / "block.ksl", project::write_block(*own));
          }
        }
      }
      if (const auto rest = left_in(lo, blocks); bug_ && !rest.empty()) {
        if (auto end = goes_back(not_whole(done_blocks_.empty() ? "root" : done_blocks_.front(), rest, {}))) return end;
        continue;
      }
      for (const auto& [blk, need] : lo.left) {
        if (!project::in_scope(blocks, blk)) ask_block(blk, need, "the builder");
      }
      if (!asked_.empty()) {
        desk_.note(id_, "its blocks are done, others are asked for something: the orchestrator goes on: " + shorten(asked_text("; "), 300));
        return std::nullopt;
      }
      tries_.unchecked = bug_;
      if (auto end = goes_back(close({{"status", bug_ ? "fixed" : "done", {}, 0}, {"note", "one agent did it: " + base::join(done_blocks_, ", "), {}, 0}}))) return end;
      continue;
    }
    if (lo.status != "unfinished") break;  // it says why it cannot
    history += fmt::format("session {} ({}): ended on a limit ({}); files: {}\n", n, tier, shorten(lo.cause, 200), lo.files.empty() ? "none" : lo.files);
    if (lo.files.empty()) break;
  }
  desk_.note(id_, "one agent did not do it: the orchestrator takes over");
  return std::nullopt;
}

// A plan of several blocks in a larger project: they change together, so one agent has them all (docs/adr/0092).
TicketRun::Step TicketRun::plan_by_one(const project::Schema& s) {
  const bool one_agent = whole_ && before_.known && agent_.empty();
  if (!one_agent || one_tried_ || !plan_.going || plan_.no != 1 || plan_.steps.empty()) return Step::next();
  std::vector<std::string> together = {current_};
  std::string words = fmt::format("- {}: {}\n", current_, plan_.why);
  for (const auto& st : plan_.steps) {
    if (std::find(together.begin(), together.end(), st.block) == together.end()) together.push_back(st.block);
    words += fmt::format("- {}: {}\n", st.block, st.why);
  }
  const auto tier = one_session(desk_, s, together);
  if (!tier) return Step::next();
  plan_.steps.clear();
  plan_.going = false;
  current_ = "root";
  if (auto end = by_one(together, *tier, words)) return *end;
  return Step::visit();
}

}  // namespace kk::agents
