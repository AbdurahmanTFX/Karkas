#include "ticket_run.hpp"

#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/router.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/whole.hpp"
#include "kk/analysis/cmake.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

// A repair was as good as the cases its author had thought of: its own tests passed, and the same bug came back by another way
// (docs/adr/0100). So somebody else tries to break it before the ticket closes, and its author gets back what broke it.
namespace kk::agents {

namespace {

constexpr std::size_t kDiffRoom = 24 * 1024;     // for the changes in the task of who tries the repair; the rest it reads itself
constexpr std::size_t kLongestTest = 1U << 20;   // a longer file is not put back
constexpr std::string_view kStill = "\nAfter the last repair the tests still say:\n";

// The changes of a repair as its tester reads them.
std::string changes_text(const std::vector<RepairRecord::Change>& changes) {
  std::string out;
  std::vector<std::string> rest;
  for (const auto& c : changes) {
    const auto text = fmt::format("=== {} ({})\n{}", c.file, c.block, c.diff);
    if (out.size() + text.size() <= kDiffRoom) out += text;
    else if (out.empty()) out = base::truncate_utf8(text, kDiffRoom) + "\n(... read the rest in the file)\n";
    else rest.push_back(c.file);
  }
  if (!rest.empty()) out += "(changed as well, read them: " + base::join(rest, ", ") + ")\n";
  return out;
}

// The stronger of two tiers by the way a step up takes; `a` when that does not lead to `b`.
std::string stronger_of(const project::Config& cfg, const std::string& a, const std::string& b) {
  std::set<std::string> seen;
  for (auto t = a; !t.empty() && seen.insert(t).second; t = next_tier(cfg, t)) {
    if (t == b) return b;
  }
  return a;
}

// Whether a session can be given this tier. In the mode mcp the client answers for every one, karkas.toml need not name a model for it.
bool is_a_tier(const project::Config& cfg, const std::string& tier) { return !tier.empty() && cfg.role_tier(tier).has_value(); }

// What a session says of itself.
std::string words_of(const LeafOutcome& lo) { return lo.cause + (lo.cause.empty() || lo.fix.empty() ? "" : "; ") + lo.fix; }

// The blocks of a repair built when their worker was done with them: when they do not now, it is for the new tests.
bool tests_do_not_build(const build::TestRun& run, const std::vector<std::string>& blocks) {
  if (run.build_ok || !run.cut.empty()) return false;
  return run.broken.empty() || std::ranges::any_of(run.broken, [&](const std::string& b) { return std::ranges::contains(blocks, b); });
}

// Whether what the tests say is about this file: its path, or its name.
bool names(const std::string& said, const std::string& file) { return base::contains(said, file) || base::contains(said, fs::path(file).filename().string()); }

// The files of the folders a look may write to, as they are; nothing for the text of a very long one.
using Files = std::map<std::string, std::optional<std::string>>;  // by path from the project root
Files files_in(const fs::path& root, const std::set<fs::path>& folders) {
  Files out;
  for (const auto& d : folders) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code no;
      if (!it->is_regular_file(no)) continue;
      auto& was = out[base::rel_str(root, it->path())];
      if (it->file_size(no) > kLongestTest) continue;
      if (auto text = base::read_file(it->path())) was = std::move(*text);
    }
  }
  return out;
}

// What a look wrote goes, and what it changed is as it was. Only its files: somebody else may write in the same folder.
void put_back(const fs::path& root, const Files& were, const std::set<std::string>& wrote) {
  for (const auto& f : wrote) {
    const auto was = were.find(f);
    std::error_code ec;
    if (was == were.end()) fs::remove(root / f, ec);
    else if (was->second) (void)base::write_file(root / f, *was->second);
  }
}

}  // namespace

std::string left_in(const LeafOutcome& lo, const std::vector<std::string>& blocks) {
  std::string out;
  for (const auto& [block, what] : lo.left) {
    if (project::in_scope(blocks, block)) out += "- " + block + ": " + shorten(what, 300) + "\n";
  }
  return out;
}

// What the repair of this bug changed, as long as nobody but its author has tried it as it is now.
std::vector<RepairRecord::Change> TicketRun::untried(const project::Schema& s) const {
  if (!bug_ || !(agent_.empty() || agent_ == "worker")) return {};
  auto changes = record_.changes(s);
  if (record_.stood(changes)) changes.clear();
  return changes;
}

// The files of these blocks as they are before an agent of this bug writes to them (none = all of the project).
void TicketRun::keep_as_they_are(const std::vector<std::string>& blocks) {
  const auto s = desk_.schema();
  if (!s) return;
  std::vector<std::string> ids;
  for (const auto& b : s->blocks) {
    if (project::in_scope(blocks, b.id)) ids.push_back(b.id);
  }
  record_.keep(*s, ids);
}

// The session of an agent is over: `tier` wrote the repair, if it wrote anything.
void TicketRun::written_by(const std::string& tier) {
  if (!bug_) return;
  record_.written_by(tier);
  if (const auto s = desk_.schema()) record_.settle(*s);
}

// A run that ended while the repair waited to be tried goes on there: nobody is asked again for the block and its cause.
TicketRun::Ended TicketRun::go_on_at_the_try() {
  RepairRecord::drop_closed(desk_.root, desk_.tickets);
  if (!record_.tests().empty()) list_tests(false);
  if (force_ || record_.waiting().empty()) return std::nullopt;
  const auto s = desk_.schema();
  if (!s) return std::unexpected(s.error());
  const auto changes = untried(*s);
  if (changes.empty()) return std::nullopt;
  for (const auto& c : changes) {
    if (!std::ranges::contains(done_blocks_, c.block)) done_blocks_.push_back(c.block);
  }
  if (auto step = close(record_.waiting()); step.ends()) return step.text();
  return std::nullopt;
}

// Another agent than its author tries to break the repair of a bug before the ticket closes. Next: it stands, or there is nothing to try.
// A visit: it broke, and the worker of the block is told how. The end: stopped, nobody could try it, or it broke too often.
TicketRun::Step TicketRun::try_to_break(std::vector<project::ResultLine>& lines) {
  const auto s = desk_.schema();
  if (!s) return Text(std::unexpected(s.error()));
  const auto changes = untried(*s);
  if (changes.empty()) return Step::next();
  if (!testers_) {
    if (!std::exchange(tries_.off_said, true)) lines.push_back({"note", "nobody but its author tried the repair: the tester is switched off", {}, 0});
    return Step::next();
  }
  auto look = look_at(*s, changes, lines);
  // Nobody ran the tests after the repair: when they fail, the check of the whole project has that repaired first.
  if (std::exchange(tries_.unchecked, false) && !tests_after(*s, look.blocks).fails.empty()) return Step::next();
  record_.waits(lines, look.said);
  desk_.set_status(id_, project::TicketStatus::Verifying);

  const auto at = look.blocks.size() == 1 ? look.blocks.front() : std::string("root");
  const bool pinned = !desk_.cfg.pin(look.blocks.front(), "tester").tier.empty();
  const auto were = files_in(desk_.root, test_folders(*s, look.blocks));
  for (const auto& [file, text] : were) {  // in the folder of an imported project's tests a new one may have to be named in a file that is there
    const bool ours = std::ranges::any_of(look.blocks, [&](const std::string& b) { return !s->find(b)->external() && file.starts_with(s->find(b)->dir + "/"); });
    if (ours && !std::ranges::contains(record_.tests(), file)) look.keep.push_back(file);
  }
  std::set<std::string> wrote;
  bool unbuilt = false;
  const auto drop_tests = [&] {  // tests that do not build are of no use to anybody, and the project builds without them
    if (!unbuilt) return;
    put_back(desk_.root, were, wrote);
    record_.add_tests({});
  };
  const auto nobody = [&](const std::string& why) {
    drop_tests();
    return nobody_tried(lines, why);
  };
  for (bool again = false;; again = true) {
    look.no = ++tries_.looks;
    look.earlier = record_.looks();
    const auto lo = have_a_look(look, at);
    for (const auto& f : base::split(lo.files, ',')) {
      if (auto file = std::string(base::trim(f)); !file.empty()) wrote.insert(std::move(file));
    }
    record_.add_tests({wrote.begin(), wrote.end()});
    list_tests(false);
    if (lo.status == "cancelled") return stopped("tester", at);
    if (lo.status == "unavailable") return nobody(lo.cause);
    const auto now = tests_after(*s, look.blocks);
    if (base::cancel_requested()) return stopped("tester", at);
    if (!now.error.empty()) return nobody("the tests could not run: " + now.error);

    unbuilt = now.unbuilt;
    std::string unsaid;  // why this look says nothing about the repair
    if (unbuilt) {
      unsaid = "its tests do not build:\n" + base::truncate_utf8(now.run.build_summary, 1500);
      if (again && lo.status == "failed") {  // what it found is said without them
        drop_tests();
        return broke(now.block, how_it_broke(now.block, lo, {}), look, lo, lines);
      }
    } else if (lo.status == "failed" || !now.fails.empty()) {
      return broke(now.block, how_it_broke(now.block, lo, now.fails), look, lo, lines);
    } else if (!now.run.cut.empty()) {
      return nobody("the tests did not end, as before the ticket: " + now.run.cut);
    } else if (lo.status != "done") {
      unsaid = "it came to no end (" + lo.cause + ")";
    } else if (look.tests && record_.tests().empty()) {
      unsaid = "it wrote no test";
    }
    // The second look is the last one: its word counts without a test, its tests without a word.
    if (unsaid.empty() || (again && !unbuilt && (lo.status == "done" || !record_.tests().empty()))) {
      record_.stands(changes);
      const auto tests = base::join(record_.tests(), " ");
      const auto said = lo.status == "done" ? fmt::format("and could not, {}: {}", tests.empty() ? "without a test" : "with " + tests, shorten(words_of(lo), 600))
                                            : fmt::format("and came to no end ({}), its tests pass: {}", lo.cause, tests);
      lines.push_back({"tests", fmt::format("another agent ({}) tried to break the repair {}", lo.tier, said), {}, 0});
      return Step::next();
    }
    if (again) return nobody(unsaid);
    record_.add_look(fmt::format("look {} ({}) says nothing yet, {}{}", look.no, lo.tier, unsaid, words_of(lo).empty() ? "" : "\n  It said: " + shorten(words_of(lo), 600)));
    if (const auto up = next_tier(desk_.cfg, look.tier); !pinned && is_a_tier(desk_.cfg, up)) look.tier = up;
  }
}

// What the tester of a repair is told, and who it is: no weaker than who wrote the repair and not the cheapest, for what is wrong with a
// repair is harder to find than what a card promises. A model the human pinned stays.
RepairLook TicketRun::look_at(const project::Schema& s, const std::vector<RepairRecord::Change>& changes, const std::vector<project::ResultLine>& lines) const {
  RepairLook look;
  for (const auto& c : changes) {
    look.changed.push_back(c.file);
    if (!std::ranges::contains(look.blocks, c.block)) look.blocks.push_back(c.block);
  }
  for (const auto* of : {&done_lines_, &lines}) {
    for (const auto& l : *of) {
      if (l.key == "cause" || l.key == "fix") look.said += "- " + l.key + ": " + l.text + "\n";
    }
  }
  if (look.said.empty()) look.said = record_.said();
  look.diff = changes_text(changes);
  const auto& cfg = desk_.cfg;
  look.tests = std::ranges::any_of(look.blocks, [&](const std::string& id) {
    if (s.find(id)->external()) return !cfg.test_dir.empty() && !cfg.test_command.empty();
    return analysis::generates_cmake(s) || analysis::has_own_cmake(desk_.root) || !cfg.test_command.empty() || !cfg.test_block_command.empty();
  });
  look.tier = cfg.pin(look.blocks.front(), "tester").tier;
  if (look.tier.empty()) {
    look.tier = desk_.tier_for("tester", "medium");
    for (const auto& least : {std::string("medium"), record_.author()}) {
      if (is_a_tier(cfg, least)) look.tier = stronger_of(cfg, look.tier, least);
    }
  }
  return look;
}

// One session of the tester, with what it leaves in the ticket.
LeafOutcome TicketRun::have_a_look(const RepairLook& look, const std::string& at) {
  desk_.say(fmt::format("{}: another agent tries to break the repair of {}, tier {}", id_, base::join(look.blocks, ", "), look.tier));
  list_tests(true);
  auto lo = run_repair_tester(desk_, id_, look);
  spend(lo.tokens, lo.cost);
  if (lo.status == "cancelled") return lo;
  desk_.trail(id_, level_entry(at == "root" ? 0 : project::trail_level(at), "tester",
                               {{"at", at}, {"model", lo.tier}, {"attempt", std::to_string(look.no)}, {"outcome", lo.status}}));
  answer_fact(at, "tester " + lo.status, words_of(lo));
  for (const auto& [block, what] : lo.left) note_bug(block, what);
  return lo;
}

// What the tests of these blocks say now, against the project before the ticket. The new tests of imported blocks belong to no block.
TicketRun::After TicketRun::tests_after(const project::Schema& s, const std::vector<std::string>& blocks) {
  After out;
  const bool imported = std::ranges::any_of(blocks, [&](const std::string& b) { return s.find(b)->external(); });
  auto run = imported ? desk_.tests->all_tests(blocks) : desk_.tests->build_and_test(blocks);
  desk_.reindex();
  out.block = std::ranges::contains(blocks, current_) ? current_ : blocks.front();
  if (!run) {
    out.error = run.error().message;
    return out;
  }
  out.run = std::move(*run);
  out.unbuilt = tests_do_not_build(out.run, blocks);
  if (before_.known) {
    std::string first;
    for (auto& r : build::regressions(s, before_, out.run)) {
      if (first.empty() && std::ranges::contains(blocks, r.block)) first = r.block;
      out.fails.push_back(std::move(r.text));
    }
    if (!first.empty()) out.block = first;
  } else if (!out.run.ok) {
    out.fails.push_back(out.run.text);
  }
  return out;
}

// What the worker is told of a repair that broke. Paths are from the project root (worker_task makes them its own).
std::string TicketRun::how_it_broke(const std::string& block, const LeafOutcome& lo, const std::vector<std::string>& fails) const {
  std::string out = fmt::format("The repair of this ticket in {} does not hold: another agent tried to break it.\n", block);
  if (!lo.cause.empty()) out += "What breaks: " + shorten(lo.cause, 600) + "\n";
  if (!lo.fix.empty()) out += (lo.status == "failed" ? "Where it looks for the cause: " : "What it tried: ") + shorten(lo.fix, 600) + "\n";
  if (!record_.tests().empty()) {
    out += "Its tests: " + base::join(record_.tests(), ", ") + ". They stay as they are: when one asks for something wrong, report status=needs_tester with the flaw in cause.\n";
  }
  if (fails.empty()) {
    out += "No test shows it yet: first write the one that does. When it cannot happen, report status=needs_tester and say why in cause.\n";
  } else {
    out += "What the tests say:\n" + base::truncate_utf8(base::join(fails, "\n"), 2000) + "\n";
  }
  return out + "Repair the cause, so that no way leads to it any more, and not this case alone: look for every place with the same mistake. Then try "
               "your repair as it was tried here: random input with a fixed seed, at the sizes of the real program, its operations mixed in long sequences.";
}

// The repair does not hold: the worker of the block is told how; after kMaxBreaks of them it is a human's.
TicketRun::Step TicketRun::broke(const std::string& block, const std::string& how, const RepairLook& look, const LeafOutcome& lo, const std::vector<project::ResultLine>& lines) {
  const auto said = words_of(lo).empty() ? std::string("its tests fail") : words_of(lo);
  record_.add_look(fmt::format("look {} ({}) broke it: {}{}", look.no, lo.tier, shorten(said, 1200),
                               record_.tests().empty() ? "" : ". Its tests: " + base::join(record_.tests(), ", ")));
  return not_over(block, how, "another agent (" + lo.tier + ") broke it: " + shorten(said, 300), lines);
}

TicketRun::Step TicketRun::not_over(const std::string& block, const std::string& how, const std::string& what, const std::vector<project::ResultLine>& lines) {
  record_.broke(block, how);
  const auto from = current_ == "root" ? std::string() : current_ + ": ";
  for (const auto& l : lines) {  // what was done until now stays in the result
    if (l.key == "cause" || l.key == "fix" || l.key == "files") done_lines_.push_back({l.key, from + l.text, {}, 0});
  }
  done_lines_.push_back({"note", fmt::format("the bug was not gone from {}: {}", block, what), {}, 0});
  desk_.note(id_, fmt::format("the bug is not gone from {}: {}", block, what));
  if (++tries_.breaks > kMaxBreaks) {
    std::vector<project::ResultLine> end = {{"status", "escalated", {}, 0},
                                            {"cause", fmt::format("fixed in part: {} repairs were not enough; {}: {}", tries_.breaks, block, what), {}, 0}};
    if (!record_.tests().empty()) end.push_back({"note", "the tests that show it stay: " + base::join(record_.tests(), " "), {}, 0});
    return finish(project::TicketStatus::Escalated, std::move(end));
  }
  for (const auto& b : done_blocks_) answered_.erase(b);
  current_ = block;
  return Step::visit();
}

// Who repaired it says itself that something of the bug is left in its own block: no bug of its own and no work of another block, the ticket
// goes on with it.
TicketRun::Step TicketRun::not_whole(const std::string& block, const std::string& rest, const std::vector<project::ResultLine>& lines) {
  return not_over(block,
                  fmt::format("The repair of this ticket in {} is not whole. Its author leaves this of the bug:\n{}Repair it too, so that no way leads to the bug any "
                              "more. What is repaired stays.",
                              block, rest),
                  "who repaired it leaves this: " + shorten(rest, 400), lines);
}

// The tests that show how the repair of an imported block breaks fail after the next one too: they run here first, with all tests of the
// project (a worker of Karkas' own blocks has them in its session). No other tester is asked to bring them in line with the code.
TicketRun::Step TicketRun::still_broken(const Work& w) {
  if (w.green || !w.tr || !w.tr->build_ok || record_.how().empty()) return Step::next();
  if (std::ranges::none_of(record_.tests(), [&](const std::string& f) { return names(w.tr->text, f); })) return Step::next();
  auto how = record_.how();
  if (const auto at = how.find(kStill); at != std::string::npos) how.erase(at);
  how += std::string(kStill) + base::truncate_utf8(w.tr->text, 2000);
  return not_over(current_, how, "the tests that show it still fail", {{"cause", w.lo.cause, {}, 0}, {"fix", w.lo.fix, {}, 0}, {"files", w.lo.files, {}, 0}});
}

// Who repairs says that what broke the repair is wrong: the tester looks again, with the objection.
TicketRun::Step TicketRun::test_in_doubt(const std::string& who, const LeafOutcome& lo) {
  answer_fact(who, lo.status, words_of(lo));
  record_.add_look(fmt::format("{} answers that this is wrong and the code is right: {}\n  Look at it anew. When that is so, correct your test and "
                               "say so; when it is not, leave the test failing and say why.",
                               who, shorten(words_of(lo), 1000)));
  record_.broke(record_.at(), "");
  return close({{"status", "fixed", {}, 0}});
}

// The repair is in place and nobody could try it: the ticket waits for that, and its next run goes on there.
TicketRun::Step TicketRun::nobody_tried(std::vector<project::ResultLine> lines, const std::string& why) {
  for (auto& l : lines) {
    if (l.key == "status") l.text = "escalated";
  }
  lines.push_back({"note", fmt::format("the repair is in place, and nobody but its author tried it: {}. Run the ticket again, it goes on there", shorten(why, 400)), {}, 0});
  return finish(project::TicketStatus::Escalated, std::move(lines));
}

// Another bug the tester met on the way: a ticket of its own, unless its block has an open one, which may be about the same.
void TicketRun::note_bug(const std::string& block, const std::string& what) {
  const auto s = desk_.schema();
  if (!s || what.empty()) return;
  std::string open;
  if (const auto bugs = project::open_bugs(desk_.tickets, *s)) {
    if (const auto of = bugs->find(block); of != bugs->end()) {
      for (const auto& t : of->second) {
        if (t.id != id_) open += (open.empty() ? "" : ", ") + t.id;
      }
    }
  }
  auto where = open.empty() ? std::string() : fmt::format("; {} of {} may be about it", open, block);
  if (open.empty()) {
    std::vector<std::string> facts = {fmt::format("evidence seen while the repair of {} was tried", id_)};
    if (s->find(block) != nullptr) facts.push_back("block " + block);
    const auto t = desk_.tickets.create(project::TicketKind::Bug, "tester", what, facts);
    where = t ? ", noted as " + t->id : ", not noted: " + t.error().message;
  }
  done_lines_.push_back({"note", fmt::format("another bug, not repaired here: {}{}", shorten(what, 300), where), {}, 0});
}

// The test command of an imported project gets the tests of this ticket in KK_TEST_FILES (docs/adr/0029); `more_come`: also the ones the
// session that begins now writes.
void TicketRun::list_tests(bool more_come) const {
  if (desk_.cfg.test_dir.empty()) return;
  const auto own = in_test_dir(base::join(record_.tests(), ","));
  (void)base::write_file(ticket_tests_, fmt::format("# {}{}\n{}", id_, more_come ? fmt::format(" since={}", base::unix_now()) : "", own.empty() ? "" : base::join(own, "\n") + "\n"));
}

// The folders the tester of a repair may write to (Sandbox::tests_only).
std::set<fs::path> TicketRun::test_folders(const project::Schema& s, const std::vector<std::string>& blocks) const {
  std::set<fs::path> out;
  for (const auto& id : blocks) {
    if (!s.find(id)->external()) out.insert(s.block_dir(id) / s.project.dirs.tests / "unit");
    else if (!desk_.cfg.test_dir.empty()) out.insert(desk_.root / desk_.cfg.test_dir);
  }
  return out;
}

// The tier of the next repair after one that did not hold: above its author's. "" = as always.
std::string TicketRun::stronger_author(const std::string& block) const {
  if (record_.author().empty() || !desk_.cfg.pin(block, "worker").tier.empty()) return {};
  const auto up = next_tier(desk_.cfg, record_.author());
  return is_a_tier(desk_.cfg, up) ? up : record_.author();
}

// The tests that show how the repair of this ticket breaks fail until it holds, and one that was being written when the last run ended may not
// even build: that is no failure of before the ticket.
void TicketRun::leave_out_own_tests(build::TestRun& run) const {
  if (record_.tests().empty() || run.ok || !run.cut.empty()) return;
  const auto own = [&](const std::string& said) { return std::ranges::any_of(record_.tests(), [&](const std::string& f) { return names(said, f); }); };
  if (!run.build_ok) {
    if (run.errors.empty() || !std::ranges::all_of(run.errors, own)) return;
    run.build_ok = true;
    run.broken.clear();
  }
  for (auto& t : run.blocks) std::erase_if(t.failures, own);
  run.ok = std::ranges::all_of(run.blocks, [](const build::BlockTests& t) { return t.failures.empty(); });
}

}  // namespace kk::agents
