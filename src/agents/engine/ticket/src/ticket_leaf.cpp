#include "ticket_run.hpp"

#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/step_text.hpp"
#include "kk/agents/worker.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/build_files.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/shop/taking.hpp"

namespace kk::agents {

namespace {

// The block whose listed file the first error line of a build names ("source/X.cpp:3:1: error: ..."), or ""
// (an imported project: the code lives in the files of the cards; ADR 0028).
// A linker error names no file ("<artificial>:(.text+0x9): undefined reference to `Panel::Panel(Player&)'"): its
// symbol's class or function is looked up as the stem of a block's file (source/Panel.cpp), as an imported
// project names them (docs/adr/0030; Endless Sky's round 3 escalated on such a line).
std::string block_of_build_error(const project::Schema& s, const std::string& summary) {
  std::map<std::string, std::string> owner;
  std::map<std::string, std::string> by_stem;
  const auto in_folder = [&](const std::string& file) {  // a block of Karkas' own beside imported ones
    std::string best;
    std::size_t longest = 0;
    for (const auto& b : s.blocks) {
      if (!b.has_code() || b.external() || b.dir.size() < longest || !file.starts_with(b.dir + "/")) continue;
      best = b.id;
      longest = b.dir.size();
    }
    return best;
  };
  for (const auto& b : s.blocks) {
    for (const auto& f : b.file_list()) {
      owner[f] = b.id;
      if (project::is_code_file(fs::path(f))) by_stem.emplace(base::to_lower(fs::path(f).stem().string()), b.id);
    }
  }
  for (const auto& line : base::split(summary, '\n')) {
    if (!base::contains(line, "error") && !base::contains(line, "undefined") && !base::contains(line, "multiple definition")) {
      continue;
    }
    auto colon = line.find(':');
    if (colon != std::string::npos && colon != 0) {
      if (auto it = owner.find(line.substr(0, colon)); it != owner.end()) return it->second;
      if (auto own = in_folder(line.substr(0, colon)); !own.empty()) return own;
    }
    for (const auto& name : build::link_error_names(line)) {
      if (auto it = by_stem.find(base::to_lower(name)); it != by_stem.end()) return it->second;
    }
  }
  return {};
}

// Imported code keeps its own build, which passes or fails as a whole, also for the blocks written beside it.
bool beside_imported(const project::Schema& s) {
  return std::ranges::any_of(s.blocks, [](const project::Block& b) { return b.external(); });
}

}  // namespace

std::map<std::string, std::string> block_files_state(const fs::path& root, const project::Schema& s, const project::Block& b) {
  std::map<std::string, std::string> out;
  auto put = [&](const fs::path& rel) {
    auto text = base::read_file(root / rel);
    out[rel.generic_string()] = text ? fmt::format("{:016x}", base::fnv1a64(*text)) : "-";
  };
  if (b.external()) {
    for (const auto& f : b.file_list()) put(fs::path(f));
    return out;
  }
  std::error_code ec;
  const auto dir = s.block_dir(b.id);
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec) || it->path().filename() == "block.ksl") continue;
    put(fs::relative(it->path(), root, ec));
  }
  return out;
}

// A block with code: its worker, with routing and escalation, then the check of what it did (11.2).
TicketRun::Step TicketRun::work(const Visit& at) {
  desk_.set_status(id_, project::TicketStatus::Fixing);
  const auto [task, fix_tier] = worker_task(at);
  Work w{.at = at, .lo = {}, .files_before = {}, .regression = {}, .tr = {}, .verify = {}, .broke = {}, .inv_line = {}};
  auto& lo = w.lo;
  if (desk_.cfg.done_needs_change) w.files_before = block_files_state(desk_.root, *at.s, *at.b);
  if (bug_) record_.keep(*at.s, {current_});
  lo = run_worker(desk_, {.block = current_,
                         .ticket = id_,
                         .task = task,
                         .difficulty = difficulty_,
                         .tier = fix_tier,
                         .approve_now = approve_now(current_),
                         .before = before_,
                         .keep = record_.tests()});
  spend(lo.tokens, lo.cost);
  written_by(lo.tier);
  if (lo.status == "cancelled") return stopped("worker", current_);
  if (lo.status == "done" || lo.status == "fixed" || lo.status == "needs_tester") {
    for (const auto& [blk, what] : lo.left) {
      if (blk != current_) ask_block(blk, what, current_);
    }
  }
  if (changed_nothing(w)) {
    current_ = "root";
    return Step::visit();
  }
  if (lo.status == "done" || lo.status == "fixed") asked_.erase(current_);  // its worker read what was asked of it
  if (lo.status == "needs_tester" && !record_.how().empty() && !record_.looks().empty()) return test_in_doubt("the worker of " + current_, lo);
  blames_behavior_test(lo);
  if (auto step = stale_test_stops_worker(w); !step.goes_on()) return step;
  if (lo.status == "fixed" || lo.status == "done") return check_work(w);
  if (lo.status == "needs_tester") return behavior_.tested ? correct_behavior_test(w) : correct_contract_test(w);
  if (lo.status == "not_here" || lo.status == "needs_info") return not_here_answer(w);
  if (lo.status == "needs_contract_change") return contract_change(w);
  return finish(project::TicketStatus::Escalated,
                {{"status", "escalated", {}, 0},
                 {"cause", lo.cause, {}, 0},
                 {"note",
                  fmt::format("the worker of {} ended with {}{}; a human gets the ticket with its full history", current_,
                              lo.status.empty() ? "no result" : lo.status,
                              lo.tokens.input + lo.tokens.output + lo.tokens.cache_write() + lo.tokens.cache_read == 0
                                  ? " before any model call"
                                  : ""),
                  {},
                  0}});
}

// What the worker is asked: the ticket's part of its block, and what this run already knows about it.
std::pair<std::string, std::string> TicketRun::worker_task(const Visit& at) {
  std::string task = bug_ ? "Find and fix the cause of the bug in the ticket. Add a unit test that reproduces it first."
                         : "Implement the part of the ticket's change that belongs to this block. If other blocks must "
                           "change too, do not wait for them: finish this block and name them in left.";
  std::string fix_tier;
  if (!record_.how().empty()) {  // somebody broke the repair (docs/adr/0100)
    task = record_.how();
    if (const auto* b = at.b; !b->external()) task = base::replace_all(task, b->dir + "/", "");  // the paths as its tools take them
    fix_tier = stronger_author(current_);
  }
  if (auto rt = retask_.find(current_); rt != retask_.end()) {
    task = rt->second + "\n" + task;
    retask_.erase(rt);
  } else if (!full_build_.retask.empty()) {
    task = full_build_.retask + "\n" + task;  // the block the orchestrator chose for a failing full build
  }
  full_build_.retask.clear();
  if (!before_.broken.empty()) {
    task += before_.broken.contains(current_)
                ? "\nThis block did not build before the ticket (the errors are in the last build/test): your part includes making it build."
                : fmt::format("\nBroken before this ticket and not yours: {}. Do not fix or work around them; a check that fails only there "
                              "does not hold your part.",
                              base::join(std::vector<std::string>(before_.broken.begin(), before_.broken.end()), ", "));
  }
  // A send after a failing behaviour test: the test's output with the orchestrator's why, and a stronger model
  // (Endless Sky C3: two cheap fixes missed that Actor() is empty for kills the orchestrator had explained).
  behavior_.fix_now = behavior_.fixes > 0 && !behavior_.retask.empty();
  if (behavior_.fix_now) {
    task = behavior_.retask + "\n" + task;
    fix_tier = behavior_.fixes == 2 ? "medium" : "strong";
    if (desk_.cfg.tier(fix_tier) == nullptr) fix_tier.clear();
    --behavior_.fixes;
    if (behavior_.fixes == 0) behavior_.retask.clear();
  }
  if (auto f = found_.find(current_); f != found_.end()) task += "\n" + f->second;
  if (auto a = asked_.find(current_); a != asked_.end()) task += "\nOther blocks of this ticket need this from yours:\n- " + base::join(a->second, "\n- ");
  return {task, fix_tier};
}

// A done or fixed with no file of the block changed (and no change of its card) did nothing: the orchestrator
// hears it instead of the plan going on as if the part were in place (docs/adr/0031, bugs.txt 14).
bool TicketRun::changed_nothing(const Work& w) {
  const auto& lo = w.lo;
  if (!desk_.cfg.done_needs_change || (lo.status != "done" && lo.status != "fixed") || !lo.api_note.empty()) return false;
  auto card = project::load_block_file(w.at.s->block_dir(current_) / "block.ksl", current_);
  if (block_files_state(desk_.root, *w.at.s, card ? *card : *w.at.b) != w.files_before) return false;
  const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
  answer_fact(current_, "not_here", "reported " + lo.status + " but changed no file of the block: " + said);
  answered_[current_] = "reported " + lo.status + " without changing a file: " + shorten(said, 160);
  desk_.note(id_, fmt::format("{} reported {} but changed no file of its block: back to the orchestrator", current_, lo.status));
  return true;
}

// The work of the block against the whole project: its build and tests, the testers it needs, its history, then what comes next.
TicketRun::Step TicketRun::check_work(Work& w) {
  desk_.set_status(id_, project::TicketStatus::Verifying);
  add_new_files(w);
  build_and_test(w);
  if (base::cancel_requested()) return stopped("", current_);
  if (auto step = still_broken(w); !step.goes_on()) return step;
  if (auto step = stale_tests_fail(w); !step.goes_on()) return step;
  // The full build of an imported project fails: the block whose file an error names gets the errors
  // as its task (twice at most) instead of the human at once (ADR 0028).
  if (!w.green && w.tr && !w.tr->build_ok && w.tr->cut.empty() && beside_imported(*w.at.s)) {
    if (auto step = full_build_failed(w); !step.goes_on()) return step;
  }
  write_history(w);
  if (auto step = test_new_invariants(w); !step.goes_on()) return step;
  if (auto step = test_behavior(w); !step.goes_on()) return step;
  if (bug_ || !w.green) return work_ends(w);
  if (behavior_.fix_now) {
    // The fix passed the build and the test command, which runs the behaviour test (KK_TEST_FILES): the test
    // passes now; no more sends for it, and the orchestrator hears it (C3 run 3 was told "still fails").
    behavior_.fixes = 0;
    behavior_.retask.clear();
    behavior_.passed = fmt::format("The behaviour test passes now, after the fix of {}.", current_);
    w.inv_line = "behaviour test passes after the fix of " + current_;
    desk_.note(id_, behavior_.passed);
  }
  return part_of_feature_done(w);
}

// A new source file of an imported block, or of one written beside such, reaches the project's own build: Karkas adds it to the
// CMakeLists.txt that names the files of its folder (no worker may edit it; docs/adr/0030).
void TicketRun::add_new_files(Work& w) {
  if (!beside_imported(*w.at.s)) return;
  auto& lo = w.lo;
  std::vector<std::string> files;
  if (!w.at.b->external()) {
    for (const auto& f : analysis::collect_code_files(*w.at.s)) {
      if (f.block == current_ && f.role == "impl" && !f.skeleton) files.push_back(f.path);
    }
  } else if (auto card = project::load_block_file(w.at.s->block_dir(current_) / "block.ksl", current_)) files = card->file_list();
  for (const auto& f : base::split(lo.files, ',')) files.emplace_back(base::trim(f));
  if (auto added = build::add_sources_to_build(desk_.root, files); !added.empty()) {
    desk_.note(id_, "Karkas added the new file(s) of " + current_ + " to the project's build: " + base::join(added, "; "));
    lo.fix += (lo.fix.empty() ? "" : " ") + std::string("(Karkas added to the build: ") + base::join(added, "; ") + ")";
  }
}

// The tests of these blocks after a step of the ticket. All of them run once, before it closes: by the check of the whole project, or here
// after the last step where there is none (docs/adr/0100).
Result<build::TestRun> TicketRun::tests_of(const std::vector<std::string>& blocks) {
  const bool more_comes = (whole_ && before_.known) || (!bug_ && plan_.going && !plan_.steps.empty());
  return more_comes ? desk_.tests->build_and_test(blocks) : desk_.tests->all_tests(blocks);
}

void TicketRun::build_and_test(Work& w) {
  const auto& s = *w.at.s;
  const auto* b = w.at.b;
  // An imported block of a feature with blocks still to come was checked by compiling its files in its
  // run; the project's full build and tests run once, after the last block (ADR 0028): Endless Sky's
  // release build with LTO took 3-5 min after every block.
  const bool defer_full = b->external() && !bug_ && plan_.going && !plan_.steps.empty();
  // An edited api/ (constant values or the card's declarations) is re-tested with every
  // dependent (12.4): a tuned number is checked where it is used.
  w.regression = build::regression_plan(s, analysis::Views(*desk_.idx).dependent_blocks(current_), current_, !w.lo.api_note.empty());
  w.tr = defer_full ? Result<build::TestRun>(build::TestRun{true, true, "", {}, "compile check ok; the full build and tests run after the last block\n"})
                    : tests_of(w.regression.labels);
  w.verify = w.tr ? shorten(w.tr->text, 300) : w.tr.error().message;
  w.green = w.tr && w.tr->ok;
  // Against the state before the ticket (docs/adr/0085): what was broken then is no failure of this block, and what
  // its work broke elsewhere does not end the plan — a later block of it may be the other half of the change, and
  // the check before closing sees the rest.
  if (w.green || !w.tr) return;
  if (!before_.known) {
    // Beside imported code there is no check from before the ticket. The part of this block is done when it compiles; whose errors stop the
    // build comes later in the plan, or gets them after its last block (bugs.txt 34).
    if (w.tr->build_ok || bug_ || !plan_.going || plan_.steps.empty() || !build::block_ok(*w.tr, current_)) return;
    w.green = true;
    w.verify = fmt::format("{} compiles; the project does not build yet for the errors of {}", current_, base::join(w.tr->broken, ", "));
    desk_.note(id_, w.verify);
    return;
  }
  const bool ended = !w.tr->cut.empty();  // neither good nor bad: the check before closing has the word (docs/adr/0100)
  if (!ended && !build::block_ok(*w.tr, current_)) return;
  for (auto& r : build::regressions(s, before_, *w.tr)) w.broke.insert(std::move(r.text));
  w.green = true;
  const auto broke = base::join(std::vector<std::string>(w.broke.begin(), w.broke.end()), "; ");
  w.verify = ended ? fmt::format("not checked by itself: the {} did not end ({})", w.tr->build_ok ? "tests" : "build", w.tr->cut) : current_ + " builds and its tests pass";
  if (!broke.empty()) w.verify += "; to settle before closing: " + shorten(broke, 300);
  else w.verify += ended ? ", before the ticket neither" : "; what still fails was broken before the ticket";
  if (!broke.empty()) desk_.note(id_, fmt::format("after {}: {}", current_, shorten(broke, 400)));
}

// The full build fails after the blocks' own checks: in another block's file (that block gets the errors), or in none (the orchestrator).
TicketRun::Step TicketRun::full_build_failed(const Work& w) {
  const auto& s = *w.at.s;
  const auto& lo = w.lo;
  const auto& tr = w.tr;
  auto now = desk_.schema();  // the worker's card may have gained files in its run
  if (auto owner = block_of_build_error(now ? *now : s, tr->build_summary); !owner.empty()) {
    // Its own second try is counted, not the first of another block. Outside of what the human limited the ticket to nobody is sent.
    if (full_build_.sent[owner] >= 2 || !project::in_scope(limit_, owner)) return Step::next();
    ++full_build_.sent[owner];
    if (owner != current_) {
      // This block's part is in place; the error is in another block's file.
      std::string what = lo.fix.empty() ? lo.cause : lo.fix;
      part_done(what, lo.files);
      done_blocks_.push_back(current_);
      answered_[current_] = "done: " + shorten(what, 160);
    }
    desk_.note(id_, fmt::format("the full build fails in a file of {}: its worker gets the errors", owner));
    retask_[owner] = "The project's full build fails after the changes of this ticket:\n" + shorten(tr->build_summary, 1500) +
                    "\nFix these errors in your files (the rest of the change is in place).";
    current_ = owner;
    return Step::visit();
  }
  // No error names a block's file: the orchestrator gets the build's errors once, not the human at once
  // (Endless Sky's round 3 escalated on a linker error right after its last block; docs/adr/0030).
  if (full_build_.asked >= 2) return Step::next();
  ++full_build_.asked;
  std::string what = lo.fix.empty() ? lo.cause : lo.fix;
  part_done(what, lo.files);
  done_blocks_.push_back(current_);
  for (const auto& blk : done_blocks_) answered_.erase(blk);
  full_build_.failure = "The project's full build fails after the blocks of this ticket, and no error names a file of a block:\n" +
                       shorten(tr->build_summary, 1500);
  full_build_.retask = "The project's full build fails after the changes of this ticket:\n" + shorten(tr->build_summary, 1500) +
                      "\nFix in your files what causes these errors (the rest of the change is in place).";
  desk_.note(id_, "the full build fails and no error names a block's file: back to the orchestrator");
  current_ = "root";
  return Step::visit();
}

// History of the leaf, written by the program (3.10); only kinds whose card takes hist
// lines (leaf, entry): a hist line in a shared card is a schema error (E08) that stops
// every agent afterwards.
void TicketRun::write_history(const Work& w) {
  const auto& lo = w.lo;
  if (w.at.b->kind != project::BlockKind::Leaf && w.at.b->kind != project::BlockKind::Entry) return;
  const auto file = w.at.s->block_dir(current_) / "block.ksl";
  if (auto blk = project::load_block_file(file, current_)) {
    blk->add_hist(id_, shorten(lo.cause.empty() ? lo.fix : lo.cause + " -> " + lo.fix, 120));
    (void)base::write_file(file, project::write_block(*blk));
  }
}

// A feature often spans blocks: the orchestrator sees what is done and sends the
// next block, or closes the ticket (11.3 for features; ADR 0020).
TicketRun::Step TicketRun::part_of_feature_done(const Work& w) {
  const auto& lo = w.lo;
  std::string what = lo.fix.empty() ? lo.cause : lo.fix;
  part_done(what, lo.files);
  if (!lo.api_note.empty()) done_lines_.push_back({"api", current_ + ": " + lo.api_note, {}, 0});
  if (!w.inv_line.empty()) done_lines_.push_back({"tests", w.inv_line, {}, 0});
  done_lines_.push_back({"verify", current_ + ": " + w.verify, {}, 0});
  done_blocks_.push_back(current_);
  answered_[current_] = "done: " + shorten(what, 160);
  answer_fact(current_, lo.status, what);
  if (static_cast<int>(done_blocks_.size()) >= kMaxLeavesDone) {
    return close({{"status", "done", {}, 0},
                  {"note", fmt::format("{} blocks done in one run; run the ticket again if more must change", kMaxLeavesDone), {}, 0}});
  }
  if (auto fin = after_done()) return *fin;
  return Step::visit();
}

// The end of a bug, and of any work after which something fails that did not before.
TicketRun::Step TicketRun::work_ends(const Work& w) {
  const auto& lo = w.lo;
  std::vector<project::ResultLine> lines = {{"status", lo.status, {}, 0}};
  if (!lo.cause.empty()) lines.push_back({"cause", lo.cause, {}, 0});
  if (!lo.fix.empty()) lines.push_back({"fix", lo.fix, {}, 0});
  if (!lo.files.empty()) lines.push_back({"files", lo.files, {}, 0});
  lines.push_back({"api", lo.api_note.empty() ? "unchanged" : lo.api_note, {}, 0});
  lines.push_back({"verify", (w.green ? "" : bad_run(w.tr)) + w.verify, {}, 0});
  if (!w.green) return finish(project::TicketStatus::Escalated, lines);
  done_blocks_.push_back(current_);
  if (const auto rest = left_in(lo, {current_}); !rest.empty()) return not_whole(current_, rest, lines);
  ask_skeletons();
  if (!asked_.empty()) {
    // The bug is fixed in this block and not gone: another one still has to change (docs/adr/0086).
    const std::string what = lo.fix.empty() ? lo.cause : lo.fix;
    part_done(what, lo.files);
    done_lines_.push_back({"verify", current_ + ": " + w.verify, {}, 0});
    answered_[current_] = lo.status + ": " + shorten(what, 160);
    answer_fact(current_, lo.status, what);
    desk_.note(id_, "not over yet, other blocks are still asked for something: back to the orchestrator: " + shorten(asked_text("; "), 300));
    current_ = "root";
    return Step::visit();
  }
  return close(std::move(lines));
}

// The block is not the place, or lacks something: to the orchestrator that planned it, else up the tree.
TicketRun::Step TicketRun::not_here_answer(const Work& w) {
  const auto& lo = w.lo;
  answer_fact(current_, lo.status, lo.cause);
  if (behavior_.fix_now) {
    // The orchestrator picked this block for the failing test: its answer goes back to it, not up the tree,
    // and the block may be sent again with a stronger model (ADR 0029).
    desk_.note(id_, fmt::format("{} could not fix the behaviour test ({}): back to the orchestrator", current_, shorten(lo.cause, 200)));
    current_ = "root";
    return Step::visit();
  }
  answered_[current_] = lo.status + ": " + shorten(lo.cause, 160);
  if (plan_.going || !plan_.steps.empty() || !agent_.empty()) {
    // A block of the orchestrator's plan: its answer goes back to the orchestrator, who planned the feature with
    // the whole ticket in view, not up the tree to a navigator that sees one group (Endless Sky round 3: the
    // needs_info of flight.engine went up to flight, down to flight.combat.ship_event, whose worker did nothing;
    // bugs.txt 13, docs/adr/0031). The plan's remaining blocks are in its next decision.
    desk_.note(id_, fmt::format("{}{} answered {}: back to the orchestrator", current_, agent_.empty() ? " of the plan" : "", lo.status));
    current_ = "root";
    return Step::visit();
  }
  std::string up = w.at.b->parent.empty() ? "root" : w.at.b->parent;
  ++not_here_[up];
  if (up == "root") orchestrator_.escalate = true;  // the orchestrator sent it to the wrong block
  current_ = up;
  return Step::visit();
}

TicketRun::Step TicketRun::contract_change(const Work& w) {
  const auto& lo = w.lo;
  // Only a KSL card diff that passes the same checks as propose_change becomes a @change.
  std::string rejected = lo.proposal_error;
  if (auto out = outside_limit(base::join(lo.proposal, "\n")); !out.empty()) {
    rejected = fmt::format("the cards of {} are outside the scope {} the human gave", out, limit_text_);
  } else if (!lo.proposal.empty()) {
    auto reason = shorten(lo.cause.empty() ? "contract change requested by the worker" : lo.cause, 200);
    auto c = shop::propose_change(desk_.root, "worker " + id_, reason, base::join(lo.proposal, "\n"));
    if (c && auto_approve(c->id)) {
      answer_fact(current_, lo.status, lo.cause);
      return Step::visit();
    }
    if (c) {
      return finish(project::TicketStatus::Escalated,
                    {{"status", "needs_contract_change", {}, 0}, {"cause", lo.cause, {}, 0}, {"note", c->id + " needs human approval (karkas approve " + c->id + ")", {}, 0}});
    }
    rejected = c.error().message;
  }
  // No applicable card diff: up to the orchestrator (11.3), which sees the worker's cause
  // and proposes the change itself, sends another block or gives the ticket to the human.
  // The block is not sent the same ticket again in this run.
  std::string cause = lo.cause;
  auto add = [&cause](const std::string& part) {
    if (part.empty()) return;
    if (!cause.empty()) cause += "; ";
    cause += part;
  };
  add(lo.fix);
  if (!rejected.empty()) add("proposal rejected: " + rejected);
  answer_fact(current_, lo.status, cause);
  answered_[current_] = "needs_contract_change: " + shorten(cause, 200);
  orchestrator_.escalate = true;  // the orchestrator's change was not enough for this block
  current_ = "root";
  return Step::visit();
}

}  // namespace kk::agents
