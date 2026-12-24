#include "ticket_run.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/tester.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

namespace {

// The inv lines a block gains by the approved changes of a ticket ("+ inv" under its "@block").
std::vector<std::string> ticket_invariants(const edit::ChangeStore& changes, const std::string& tid, const std::string& block) {
  std::vector<std::string> out;
  auto cs = changes.list();
  if (!cs) return out;
  for (const auto& c : *cs) {
    if (c.status.value != "approved") continue;
    auto from = base::split_ws(c.from.value);
    if (std::find(from.begin(), from.end(), tid) == from.end()) continue;
    std::string at;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ")) {
        at = std::string(base::trim(std::string_view(d.text).substr(7)));
        continue;
      }
      if (at == block && d.op == '+' && d.text.starts_with("inv ")) out.emplace_back(base::trim(std::string_view(d.text).substr(4)));
    }
  }
  return out;
}

}  // namespace

// Of the files a session wrote ("a, b") those that lie in the folder of the project's own tests.
std::vector<std::string> TicketRun::in_test_dir(const std::string& files) const {
  std::vector<std::string> out;
  for (const auto& f : base::split(files, ',')) {
    auto path = std::string(base::trim(f));
    std::error_code ec;
    if (!path.empty() && base::is_within(desk_.root / desk_.cfg.test_dir, desk_.root / path) && fs::is_regular_file(desk_.root / path, ec)) out.push_back(std::move(path));
  }
  return out;
}

// A fix worker that blames the behaviour test (it names the test's file) in a not_here found a flaw in the test,
// not a block to go to: the behaviour tester corrects it (Endless Sky C3 run 5: the target of the test was
// disabled from the start, the worker said so in a not_here, and the ticket went up to the orchestrator).
void TicketRun::blames_behavior_test(LeafOutcome& lo) {
  if (!behavior_.fix_now || !behavior_.tested || (lo.status != "not_here" && lo.status != "needs_info")) return;
  const std::string said = lo.cause + "\n" + lo.fix;
  for (const auto& l : base::split(base::read_file(ticket_tests_).value_or(""), '\n')) {
    auto entry = std::string(base::trim(l));
    if (entry.empty() || entry.starts_with("#")) continue;
    if (base::contains(said, entry) || base::contains(said, fs::path(entry).filename().string())) {
      desk_.note(id_, fmt::format("{} blames the behaviour test {} ({}): it goes to the behaviour tester", current_, entry,
                                lo.status));
      lo.status = "needs_tester";
      break;
    }
  }
}

// An imported worker that reports needs_tester before this ticket's behaviour test ran is blocked by an
// existing project test in [test] dir (no card lists it, and Karkas has no contract tester for imported blocks;
// bugs.txt 26 / T-0006). Let the behaviour tester inspect and update the stale test if it checked old behaviour.
TicketRun::Step TicketRun::stale_test_stops_worker(Work& w) {
  auto& lo = w.lo;
  const auto* b = w.at.b;
  if (lo.status != "needs_tester" || behavior_.tested || !b->external() || desk_.cfg.test_dir.empty()) return Step::next();
  const auto& s = *w.at.s;
  auto card_now = project::load_block_file(s.block_dir(current_) / "block.ksl", current_);
  const bool worker_wrote = !desk_.cfg.done_needs_change || !lo.api_note.empty() ||
                            block_files_state(desk_.root, s, card_now ? *card_now : *b) != w.files_before;
  auto stale = tests_of_no_block(s, desk_.cfg.test_dir, lo.cause + "\n" + lo.fix + "\n" + lo.test_text);
  const std::string ticket_req = request_of(*w.at.ticket);
  std::string what = fmt::format(
      "Ticket {}: {}\nThe worker of {} reported needs_tester because an existing test of the project fails:\n{}{}\n"
      "Failing test(s): {}\nRead the failing test(s) in {} and the changed code. If a test checks old behaviour that "
      "this ticket changes on purpose (for example, grepping an old source line) or has the flaw the worker describes, "
      "update that test to check the new behaviour (check behaviour where possible, not exact source lines) and keep "
      "everything else it checks. If the worker's code broke behaviour that should still hold, leave the test unchanged "
      "and report failed with the cause. Run test() and report done when it passes.",
      id_, shorten(ticket_req, 600), current_, shorten(lo.cause, 1000),
      lo.fix.empty() ? "" : "\nWorker note: " + shorten(lo.fix, 600),
      stale.empty() ? "(see " + desk_.cfg.test_dir + ")" : base::join(stale, " "), desk_.cfg.test_dir);
  auto bt = run_behavior_tester(desk_, current_, id_, what);
  spend(bt.tokens, bt.cost);
  if (bt.status == "cancelled") return stopped("tester", current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), "tester",
                             {{"at", current_}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
  auto tr_bt = desk_.tests->all_tests({current_});
  stale_tests_seen_.insert(current_);
  if (tr_bt && tr_bt->ok) {
    desk_.note(id_, fmt::format("the tester updated the project's test(s) after {} reported needs_tester ({})", current_,
                              shorten(bt.fix.empty() ? bt.cause : bt.fix, 200)));
    if (worker_wrote) {
      lo.status = bug_ ? "fixed" : "done";
      if (lo.fix.empty()) lo.fix = lo.cause;
    } else {
      retask_[current_] = "The tester updated the failing project test (" +
                        shorten(bt.fix.empty() ? bt.cause : bt.fix, 240) +
                        "); it passes now. Implement this block's part of the ticket.";
      return Step::visit();
    }
  } else {
    answer_fact(current_, "needs_tester",
                lo.cause + " (tester " + bt.status + ": " +
                    shorten(!bt.cause.empty() ? bt.cause : (tr_bt ? tr_bt->text : tr_bt.error().message), 240) + ")");
    answered_[current_] = "needs_tester: " + shorten(lo.cause, 160);
    desk_.note(id_, fmt::format("the project's test still fails after {} reported needs_tester: back to the orchestrator", current_));
    if (!bug_) {
      current_ = "root";
      return Step::visit();
    }
    return finish(project::TicketStatus::Escalated,
                  {{"status", "escalated", {}, 0},
                   {"cause", lo.cause, {}, 0},
                   {"note", "tester could not resolve the failing project test: " + shorten(!bt.cause.empty() ? bt.cause : (tr_bt ? tr_bt->text : tr_bt.error().message), 300), {}, 0}});
  }
  return Step::next();
}

// For imported C++ blocks run_worker only ran compile_check; the project's test suite runs here. If an
// existing unowned test in [test] dir fails because it checked old behaviour changed by this ticket, let
// the behaviour tester inspect it once before failing (bugs.txt 26 / T-0006).
TicketRun::Step TicketRun::stale_tests_fail(Work& w) {
  const auto& lo = w.lo;
  auto& tr = w.tr;
  if (w.green || !tr || !tr->build_ok || !tr->cut.empty() || !w.at.b->external() || behavior_.tested || desk_.cfg.test_dir.empty() || stale_tests_seen_.contains(current_)) {
    return Step::next();
  }
  auto stale = tests_of_no_block(*w.at.s, desk_.cfg.test_dir, tr->text);
  if (stale.empty()) return Step::next();
  stale_tests_seen_.insert(current_);
  desk_.say(fmt::format("ticket {}: the project's tests {} fail after {}; they belong to no block: the tester looks at them",
                       id_, base::join(stale, " "), current_));
  const std::string ticket_req = request_of(*w.at.ticket);
  std::string what = fmt::format(
      "Ticket {}: {}\nThe worker of {} made this change:\n{}\nAfter it the project's tests {} fail. They belong to no "
      "block, so no worker may change them:\n{}\nRead the tests and the changed code. If a test checks old behaviour "
      "that this ticket changes on purpose, update it to the new behaviour (check behaviour where possible, not exact "
      "source lines) and keep everything else it checks. If the change broke behaviour that should still hold, leave "
      "the test as it is and report failed with the cause. Run test() and report done when it passes.",
      id_, shorten(ticket_req, 600), current_, shorten(lo.fix.empty() ? lo.cause : lo.fix, 600),
      base::join(stale, " "), shorten(tr->text, 1500));
  auto bt = run_behavior_tester(desk_, current_, id_, what);
  spend(bt.tokens, bt.cost);
  if (bt.status == "cancelled") return stopped("tester", current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), "tester",
                             {{"at", current_}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
  tr = desk_.tests->all_tests(w.regression.labels);
  w.verify = tr ? shorten(tr->text, 300) : tr.error().message;
  w.green = tr && tr->ok;
  if (w.green) {
    desk_.note(id_, fmt::format("the project's tests {} checked old behaviour; the tester updated them ({})",
                              base::join(stale, " "), shorten(bt.fix.empty() ? bt.cause : bt.fix, 200)));
  }
  return Step::next();
}

// New invariants of this leaf, agreed in this ticket: the worker writes no contract tests
// (12.1), so the tester adds theirs now — or the new promises stay unchecked (flappy
// T-0013: rules.columns gained four inv lines, its contract tests stayed 12/12).
TicketRun::Step TicketRun::test_new_invariants(Work& w) {
  const auto* b = w.at.b;
  if (bug_ || !w.green || b->kind != project::BlockKind::Leaf || inv_tested_.contains(current_)) return Step::next();
  const auto invs = ticket_invariants(desk_.changes, id_, current_);
  if (invs.empty()) return Step::next();
  inv_tested_.insert(current_);
  if (!b->external() && !testers_) {
    w.inv_line = fmt::format("{}: {} new invariant(s), not covered by tests: the tester is switched off", current_, invs.size());
    return Step::next();
  }
  if (b->external()) {
    // No Karkas contract tests in imported code (ADR 0027): its new promises are the project's own
    // tests' business, and the ticket says so.
    w.inv_line = fmt::format("{}: {} new invariant(s), checked only by the project's own tests (imported block)", current_, invs.size());
    return Step::next();
  }
  std::string tt = "The card of this leaf gained these invariants in this ticket (approved changes):\n- " +
                   base::join(invs, "\n- ") +
                   own("\nThe worker has implemented them. Add a contract TEST_CASE for each one to tests/contract/, "
                       "through the api/ only; keep the existing tests (change one only when a changed or removed inv "
                       "of the card makes it wrong). Run test() and report done when the tests of the block pass; if "
                       "a new test fails because the code breaks the invariant, report done with that in cause.");
  auto tf = run_tester(desk_, current_, id_, false, tt);
  spend(tf.tokens, tf.cost);
  if (tf.status == "cancelled") return stopped("tester", current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), "tester",
                             {{"at", current_}, {"model", tf.tier}, {"attempt", "1"}, {"outcome", tf.status}}));
  auto tr2 = desk_.tests->build_and_test(w.regression.labels);
  w.verify = tr2 ? shorten(tr2->text, 300) : tr2.error().message;
  w.green = tr2 && tr2->ok;
  if (!w.green && tr2 && before_.known && build::block_ok(*tr2, current_)) {
    const auto now = build::regressions(*w.at.s, before_, *tr2);
    w.green = std::all_of(now.begin(), now.end(), [&](const build::Regression& r) { return w.broke.contains(r.text); });
  }
  if (w.green) {
    w.inv_line = tf.status == "done"
                     ? fmt::format("{}: contract tests for {} new invariant(s) by the tester", current_, invs.size())
                     : fmt::format("{}: no contract tests for its {} new invariant(s) yet (tester {}: {})", current_,
                                   invs.size(), tf.status, shorten(tf.cause, 160));
  } else if (tf.status == "done") {
    // The new tests fail against the code: once more to the worker, with the failures.
    answer_fact(current_, "tester", "contract tests for the new invariants added; they fail: " + w.verify);
    retask_[current_] = "The tester added contract tests for the new invariants of this block and they fail:\n" + w.verify +
                      own("\nMake them pass without touching tests/contract; if a test checks what the card does not "
                          "say, report needs_tester with the flaw.");
    return Step::visit();
  }
  return Step::next();
}

// The behaviour of the finished feature of an imported project (ADR 0029): after its last block and the
// full build, a test in the project's own framework. Compiling is not enough (Endless Sky, method B: a
// counter that compiled, saved and showed, and never counted). A failing test goes to the orchestrator.
TicketRun::Step TicketRun::test_behavior(Work& w) {
  const auto& lo = w.lo;
  if (bug_ || !w.green || !w.at.b->external() || !plan_.steps.empty() || behavior_.tested || desk_.cfg.test_dir.empty() ||
      desk_.cfg.test_command.empty()) {
    return Step::next();
  }
  behavior_.tested = true;
  if (!testers_) {
    w.inv_line = "no behaviour test of the feature: the tester is switched off";
    return Step::next();
  }
  std::string what = fmt::format("Ticket {}: {}\nWhat the workers did:\n", id_,
                                 request_of(*w.at.ticket));
  for (const auto& l : done_lines_) {
    if (l.key == "fix") what += "- " + l.text + "\n";
  }
  what += "- " + current_ + ": " + (lo.fix.empty() ? lo.cause : lo.fix) + "\n";
  // From here the test command gets the files the tester writes into the test folder: its own test()
  // runs its test (KK_TEST_FILES; "since" = files written from now on).
  const std::string list_head = fmt::format("# {} since={}\n", id_, base::unix_now());
  (void)base::write_file(ticket_tests_, list_head);
  auto bt = run_behavior_tester(desk_, current_, id_, what);
  spend(bt.tokens, bt.cost);
  if (bt.status == "cancelled") return stopped("tester", current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), "tester",
                             {{"at", current_}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
  const auto files = in_test_dir(bt.files);
  if (!files.empty()) (void)base::write_file(ticket_tests_, list_head + base::join(files, "\n") + "\n");
  auto tr3 = files.empty() ? Result<build::TestRun>(kk::fail("tester", "no test file in the test folder"))
                           : desk_.tests->all_tests({current_});
  if (base::cancel_requested()) return stopped("tester", current_);
  const bool ended = tr3 && !tr3->cut.empty();
  if (tr3 && tr3->ok) {
    w.inv_line = fmt::format("behaviour test {} passes: {}", base::join(files, " "), shorten(bt.fix, 200));
  } else if (ended && !before_.cut.empty()) {
    // The project's tests did not end before the ticket either: nobody knows whether they came to the new one (docs/adr/0100).
    w.inv_line = fmt::format("behaviour test {} is written and not checked: the tests did not end ({})", base::join(files, " "), tr3->cut);
  } else if (tr3 && tr3->build_ok) {
    // The project builds, the feature does not do what the test checks.
    const std::string bad = ended ? "does not end" : "fails";
    behavior_.failure = fmt::format("The behaviour test {} written for this ticket {} after the last block:\n{}{}",
                                   base::join(files, " "), bad, shorten(tr3->text, 1500),
                                   bt.cause.empty() ? "" : "\nThe tester: " + shorten(bt.cause, 400));
    behavior_.fixes = 2;
    behavior_.retask = fmt::format("The behaviour test {} of this ticket {} after the blocks were done:\n{}\nMake your block's part "
                                  "do what the test checks; run test() (it runs the test too) and do not change the test. "
                                  "If the test itself is wrong (what it waits for cannot happen, or it checks what the "
                                  "request does not ask), report status=needs_tester with the flaw in cause.",
                                  base::join(files, " "), bad, shorten(tr3->text, 1500));
    std::string done_what = lo.fix.empty() ? lo.cause : lo.fix;
    part_done(done_what, lo.files);
    done_lines_.push_back({"tests", fmt::format("behaviour test {} {}", base::join(files, " "), bad), {}, 0});
    done_blocks_.push_back(current_);
    // The failing test is news: every block done in this run may be sent once more to fix it (the no-circles
    // rule kept the orchestrator of Endless Sky's C3 from sending the block it had found the cause in).
    for (const auto& blk : done_blocks_) answered_.erase(blk);
    desk_.note(id_, fmt::format("the behaviour test {} {}: back to the orchestrator", base::join(files, " "), bad));
    current_ = "root";
    return Step::visit();
  } else {
    w.inv_line = fmt::format("no behaviour test (tester {}: {})", bt.status,
                             shorten(!bt.cause.empty() ? bt.cause : (tr3 ? tr3->text : tr3.error().message), 200));
  }
  return Step::next();
}

// The worker found the flaw in the behaviour test of this ticket, not in its block. An imported project has
// no contract tests: the contract tester failed at once there (Endless Sky's C3 run 4, a test that waited for
// a kill that seldom came). The behaviour tester corrects its test with the finding (ADR 0029).
TicketRun::Step TicketRun::correct_behavior_test(const Work& w) {
  const auto& lo = w.lo;
  answer_fact(current_, lo.status, lo.cause);
  std::string list = base::read_file(ticket_tests_).value_or("");
  std::vector<std::string> test_files;
  for (const auto& l : base::split(list, '\n')) {
    auto entry = std::string(base::trim(l));
    if (!entry.empty() && !entry.starts_with("#")) test_files.push_back(entry);
  }
  std::string what = fmt::format(
      "The worker of {} found that the behaviour test of this ticket is wrong, not the code:\n{}{}\nThe test: {}\n"
      "Correct the test so that it checks the request reliably: what it waits for must happen for certain, and its "
      "check must hold only when the feature works. Never drop or weaken the check of the request. Run test() and "
      "report done when it passes, failed with the cause otherwise.",
      current_, shorten(lo.cause, 1200), lo.fix.empty() ? "" : "\nSuggested: " + shorten(lo.fix, 600),
      test_files.empty() ? "(see the test folder)" : base::join(test_files, " "));
  auto bt = run_behavior_tester(desk_, current_, id_, what);
  spend(bt.tokens, bt.cost);
  if (bt.status == "cancelled") return stopped("tester", current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), "tester",
                             {{"at", current_}, {"model", bt.tier}, {"attempt", "2"}, {"outcome", bt.status}}));
  for (const auto& path : in_test_dir(bt.files)) {
    if (std::find(test_files.begin(), test_files.end(), path) != test_files.end()) continue;
    test_files.push_back(path);
    list += path + "\n";
  }
  (void)base::write_file(ticket_tests_, list);
  auto tr4 = desk_.tests->all_tests({current_});
  behavior_.fixes = 0;  // the test was in doubt: no more sends of code for it
  behavior_.retask.clear();
  if (tr4 && tr4->ok) {
    behavior_.passed = fmt::format("The behaviour test passes now: {} found a flaw in it and the tester corrected it ({}).",
                                  current_, shorten(bt.fix.empty() ? bt.cause : bt.fix, 300));
    done_lines_.push_back({"tests", fmt::format("behaviour test {} passes after the tester corrected it: {}", base::join(test_files, " "), shorten(bt.fix, 200)), {}, 0});
    desk_.note(id_, fmt::format("the tester corrected the behaviour test ({} found the flaw); it passes", current_));
  } else {
    behavior_.failure = fmt::format(
        "The behaviour test is in doubt: {} found a flaw in it ({}) and the tester could not correct it:\n{}",
        current_, shorten(lo.cause, 300), shorten(tr4 ? tr4->text : tr4.error().message, 800));
    desk_.note(id_, "the tester could not correct the behaviour test: back to the orchestrator");
  }
  current_ = "root";
  return Step::visit();
}

// The cause is in a contract test of this block: the tester owns tests/contract and
// fixes it without reading impl/ (12.1); the worker's finding is its task.
TicketRun::Step TicketRun::correct_contract_test(const Work& w) {
  const auto& lo = w.lo;
  const auto* b = w.at.b;
  answer_fact(current_, lo.status, lo.cause);
  std::string fix_task = own("The worker of this block found the cause of the ticket in a contract test (tests/contract): ") +
                         lo.cause + (lo.fix.empty() ? "" : "\nSuggested fix: " + lo.fix) +
                         "\nCorrect the contract test so that it checks its invariant without this flaw. Never weaken or "
                         "drop an invariant. Run test() and report done when the tests of the block pass, failed otherwise.";
  // New invariants of the leaf in this feature go to the same tester run, not to a second one.
  std::vector<std::string> invs;
  if (!bug_ && testers_ && b->kind == project::BlockKind::Leaf && !b->external() && !inv_tested_.contains(current_)) {
    invs = ticket_invariants(desk_.changes, id_, current_);
    if (!invs.empty()) {
      inv_tested_.insert(current_);
      fix_task += own("\nThe card of this leaf also gained these invariants in this ticket: add a contract TEST_CASE for each one, "
                      "through the api/ only:\n- ") +
                  base::join(invs, "\n- ");
    }
  }
  auto tf = run_tester(desk_, current_, id_, false, fix_task);
  spend(tf.tokens, tf.cost);
  if (tf.status == "cancelled") return stopped("tester", current_);
  desk_.trail(id_, level_entry(project::trail_level(current_), "tester",
                             {{"at", current_}, {"model", tf.tier}, {"attempt", "1"}, {"outcome", tf.status}}));
  auto regression = build::regression_plan(*w.at.s, analysis::Views(*desk_.idx).dependent_blocks(current_), current_, false);
  auto tr = tests_of(regression.labels);
  std::string verify = tr ? shorten(tr->text, 300) : tr.error().message;
  const bool checked = tr && (tr->ok || (before_.known && build::block_ok(*tr, current_)));  // the rest is checked before closing (docs/adr/0085)
  bool green = tf.status == "done" && checked;
  // What both changed: the worker's files and api/ (it may have done its part before it found
  // the flawed test), then the tester's.
  std::string files = lo.files;
  std::string tester_files = tf.files.empty() ? own("tests/contract (tester)") : tf.files;
  files += (files.empty() ? "" : ", ") + tester_files;
  if (!bug_ && green) {
    // A feature goes on (flappy T-0014 closed here with its HUD part undone): this leaf is done,
    // the orchestrator sends the next block or closes.
    std::string what = shorten(tf.fix.empty() ? lo.fix : tf.fix, 300);
    done_lines_.push_back({"fix", current_ + ": " + what, {}, 0});
    done_lines_.push_back({"files", current_ + ": " + files, {}, 0});
    if (!lo.api_note.empty()) done_lines_.push_back({"api", current_ + ": " + lo.api_note, {}, 0});
    if (!invs.empty()) {
      done_lines_.push_back({"tests", fmt::format("{}: contract tests for {} new invariant(s) by the tester", current_, invs.size()), {}, 0});
    }
    done_lines_.push_back({"verify", current_ + ": " + verify, {}, 0});
    done_blocks_.push_back(current_);
    answered_[current_] = "done (after the tester fixed a contract test): " + shorten(what, 140);
    answer_fact(current_, "done", what);
    if (static_cast<int>(done_blocks_.size()) >= kMaxLeavesDone) {
      return close({{"status", "done", {}, 0},
                    {"note", fmt::format("{} blocks done in one run; run the ticket again if more must change", kMaxLeavesDone), {}, 0}});
    }
    if (auto fin = after_done()) return *fin;
    return Step::visit();
  }
  std::vector<project::ResultLine> lines = {{"status", green ? "fixed" : "escalated", {}, 0}, {"cause", lo.cause, {}, 0}};
  if (!tf.fix.empty() || !lo.fix.empty()) lines.push_back({"fix", tf.fix.empty() ? lo.fix : tf.fix, {}, 0});
  lines.push_back({"files", files, {}, 0});
  lines.push_back({"api", lo.api_note.empty() ? "unchanged" : lo.api_note, {}, 0});
  lines.push_back({"verify", (green ? "" : bad_run(tr)) + verify, {}, 0});
  if (!green) {
    lines.push_back({"note", "the tester could not make the contract tests pass; a human checks the test", {}, 0});
    return finish(project::TicketStatus::Escalated, lines);
  }
  done_blocks_.push_back(current_);
  return close(std::move(lines));
}

}  // namespace kk::agents
