#include "kk/agents/worker.hpp"

#include <algorithm>
#include <chrono>
#include <fmt/format.h>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/changes.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/repair.hpp"
#include "kk/agents/router.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/tools.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/whole.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/model.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "kk/index/code_files.hpp"
#include "kk/index/state.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The source files of an imported block's card (headers are compiled through them).
std::vector<std::string> own_sources(const core::Block& b) {
  std::vector<std::string> out;
  for (const auto& f : b.file_list()) {
    fs::path p(f);
    if (core::language_of(p) != nullptr && core::language_of(p)->id == "cpp" && !core::is_interface_file(p)) out.push_back(f);
  }
  return out;
}

// Whether an approved change of the ticket changed the card of `block` (it unfreezes that block's api).
bool ticket_changed_block(const ChangeStore& changes, const std::string& tid, const std::string& block) {
  if (tid.empty()) return false;
  auto cs = changes.list();
  if (!cs) return false;
  for (const auto& c : *cs) {
    if (c.status.value != "approved") continue;
    auto from = core::split_ws(c.from.value);
    if (std::find(from.begin(), from.end(), tid) == from.end()) continue;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ") && core::trim(std::string_view(d.text).substr(7)) == block) return true;
    }
  }
  return false;
}

LeafOutcome work_on_leaf(Desk& desk, const std::string& block, const std::string& tid, const std::string& task,
                         const std::string& difficulty, const std::string& prompt_name, const std::string& fixed_tier,
                         const LeafToolHost::ApproveNow& approve_now, const Baseline& before) {
  LeafOutcome out;
  auto s = desk.schema();
  if (!s) {
    out.status = "failed";
    out.cause = s.error().message;
    return out;
  }
  const auto* b = s->find(block);
  if (b == nullptr || !b->has_code()) {
    out.status = "failed";
    out.cause = "not a leaf: " + block;
    return out;
  }
  // An imported block: its files where they are, its headers' public part as the contract and the
  // project's own build as the check (ADR 0027).
  const bool imported = b->external();
  std::string tier = fixed_tier;
  std::string reason;
  if (auto p = desk.cfg.pin(block, "worker"); tier.empty() && !p.tier.empty()) {
    tier = p.tier;
    reason = "pinned by " + p.by;
  }
  if (tier.empty()) {
    std::lock_guard lk(desk.mu);
    auto snap = desk.idx->snapshot();
    auto runs = desk.idx->runs();
    // Self-tuning statistics: first-attempt cheap worker runs of the same bucket.
    auto rt = route_block(*s, snap, runs, block, difficulty, desk.cfg);
    reason = rt.reason;
    tier = desk.tier_for("worker", rt.tier);
  }
  desk.say(fmt::format("worker {}: tier {} ({})", block, tier, reason.empty() ? "fixed" : reason));
  const bool files_only = !imported && core::flat_blocks(s->project);
  auto system = desk.prompt(prompt_name == "worker" && imported ? "worker_imported"
                       : files_only && (prompt_name == "worker" || prompt_name == "composer") ? prompt_name + "_files" : prompt_name, {{"block", block}});
  // The focus of the context is what the plan asks of this block (its why names the functions in the
  // orchestrator's words); the ticket's prose would match plain words like "ships" (ADR 0029).
  const std::string& focus_task = task;
  auto context = context_for(desk, Role::Worker, block, focus_task);
  int level = core::trail_level(block);
  // Access to the own api/ in a ticket (ADR 0020): a frozen api lets constant values change
  // (tuning a number is not a contract change); an api unfrozen by an approved @change is
  // brought in line with the card by the worker itself. Outside tickets api/ is read-only.
  ApiAccess api_access = ApiAccess::None;
  std::string api_note;
  std::string users_note;
  if (auto users = Sandbox(*s, block, Role::Worker).user_blocks(); !users.empty()) {
    users_note = files_only ? "--- blocks that use this block (their files are readable as <block>:<file>)\n" + core::join(users, ", ") + "\n"
                 : imported ? "--- blocks that use this block (their headers are readable under their paths)\n" + core::join(users, ", ") + "\n"
                          : "--- blocks that use this block (their api/ is readable as <block>:api/<file>)\n" + core::join(users, ", ") + "\n";
  }
  const std::string imported_unfrozen_note =
      "--- headers of this block\nunfrozen by a change approved in this ticket: bring them in line with the card (add or "
      "change exactly what the card names, keep every other declaration), then the sources. Report api=changed.\n";
  if (imported) {
    // The headers' public part is what other blocks build on; the rest is free (ADR 0027). A change
    // of this ticket already approved for the block unfreezes them, as it does an api/.
    if (ticket_changed_block(desk.changes, tid, block)) {
      api_access = ApiAccess::Full;
      api_note = imported_unfrozen_note;
    } else if (b->kind == core::BlockKind::Entry) {
      // Nothing builds on the entry block and its card lists no fn (E08): its public names are free,
      // or a new global function of a script could never be added (bugs.txt 28).
      api_access = ApiAccess::Imported;
      api_note = "--- files of this block\nthe entry block: no other block builds on it, so its public names are free (a new "
                 "function, type or subcommand needs no card change).\n";
    } else {
      api_access = ApiAccess::Imported;
      api_note = "--- headers of this block (in a language without headers: its files)\ntheir public part is the contract: "
                 "keep every public or protected declaration as it is. Free: private members (fields, helper methods, "
                 "types), bodies, initial values, comments, new #include or import lines and new public constants (C/C++). "
                 "A new or changed public function, type, field or shell subcommand is a card change: report "
                 "needs_contract_change with the card line in proposal.\n";
    }
  } else if (!tid.empty() && prompt_name == "worker" && !files_only) {
    auto st = index::StateStore(desk.root).load();
    bool frozen = st && st->frozen_api.contains(block);
    bool any_frozen = st && !st->frozen_api.empty();
    bool has_api = !index::block_api_hash(index::collect_code_files(*s), block).empty();
    const bool has_fn = std::any_of(b->ports.begin(), b->ports.end(), [](const core::Port& p) { return p.dir == core::PortDir::Fn; });
    if (!has_api && has_fn) {
      // Nobody can keep a contract that is not written: without this the worker may not write the header its card
      // asks for, and every block that uses this one guesses the declarations (Test_game, docs/adr/0085).
      api_access = ApiAccess::Full;
      api_note = fmt::format("--- api/ of this block\nthere is no header yet: create api/{}.hpp with the fn lines of the card (free functions "
                             "in the namespace your code uses, or {}), include it in your impl. The other blocks include it by its "
                             "file name. Report api=changed.\n",
                             core::last_segment(block), core::target_name(block));
    } else if (frozen) {
      api_access = ApiAccess::ValuesOnly;
      api_note = "--- api/ of this block\nfrozen: its declarations, types and signatures are the contract. Values of "
                 "constants in api/ may be changed and new constexpr constants added when the ticket asks for it "
                 "(that is not a contract change).\n";
    } else if (any_frozen && has_api) {
      api_access = ApiAccess::Full;
      bool behind = false;
      std::vector<std::string> differ;
      {
        std::lock_guard lk(desk.mu);
        auto snap = desk.idx->snapshot();
        for (const auto& d : snap.drift) {
          if (d.block != block || d.code != "D04") continue;
          if (d.severity == "E") behind = true;
          else differ.push_back(d.message);
        }
      }
      // Behind its card (D04 E): the worker catches up. Other parameter counts (D04 W): either
      // side may be right. Already in line: an old unfreeze, not a request; telling it "the
      // card changed" made a worker look for work that was not there.
      if (behind) {
        api_note = "--- api/ of this block\nunfrozen and behind its card: an approved @change added declarations to the "
                   "card that api/ lacks (see the drift in the last build/test). Bring api/ in line with the card: add "
                   "or change exactly those declarations, in the style and namespace of the existing header, keep "
                   "every other declaration (new constexpr constants the ticket needs are allowed besides). Then the "
                   "impl. Report api=changed.\n";
      } else if (!differ.empty()) {
        api_note = fmt::format("--- api/ of this block\nunfrozen; api/ and the card differ: {}. When the card is right, change "
                               "api/ to match it (report api=changed); when api/ is right (say, a parameter with a default that "
                               "keeps the old calls), keep it and report needs_contract_change with the card line in proposal.\n",
                               core::join(differ, "; "));
      } else {
        // Constants are never on a card: "only what the card names" made the worker of config
        // refuse new constants a frozen api/ would take (flappy T-0014).
        api_note = "--- api/ of this block\nunfrozen but already in line with its card: as in a frozen api/, add new "
                   "constexpr constants and change values of constants when the ticket needs them (a card never names "
                   "constants); any other declaration changes only when the ticket needs one the card names and api/ "
                   "lacks.\n";
      }
    }
  }
  int at_tier = 0;
  std::string history;
  bool stale_test_asked = false;  // the tester looked at failing project tests of no block (bugs.txt 26)
  for (int attempt = 1; attempt <= 12; ++attempt) {
    // The context shows the block's files: a retry sees them as the last attempt left them, not as they were
    // before it (bugs.txt 27: the retry of workspaces.profiles was shown the old notify_profile).
    if (attempt > 1) context = context_for(desk, Role::Worker, block, focus_task);
    std::string task_text;
    bool feature_ticket = false;
    if (!tid.empty()) {
      auto t = desk.tickets.load(tid);
      if (t) {
        task_text += core::path_view(*t, block) + "\n";
        feature_ticket = t->kind.value == "feature";
      }
    }
    task_text += api_note + users_note + "--- task\n" + task + "\n--- last build/test\n" + desk.last_tests(block);
    if (!history.empty()) task_text += "--- previous attempts (do not repeat them)\n" + history;
    AgentSpec spec;
    spec.role = Role::Worker;
    spec.role_name = prompt_name == "worker" ? "worker" : prompt_name;
    spec.block = block;
    spec.ticket = tid;
    spec.tier = tier;
    spec.attempt = attempt;
    spec.system_text = system;
    spec.context_text = context;
    spec.task_text = task_text;
    spec.max_steps = desk.cfg.max_steps_worker;
    spec.max_tokens = desk.cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
    // The card as it is now: an approval in an earlier attempt may have given the block new files.
    auto now = desk.schema();
    Sandbox sandbox(now ? *now : *s, block, Role::Worker);
    sandbox.set_api_access(api_access);
    LeafToolHost host(std::move(sandbox), Role::Worker, *desk.tests, {block});
    {  // the project commands pinned for this block (docs/adr/0068)
      std::vector<std::string> tools;
      for (const auto& sp : core::pins_for(now ? *now : *s, block)) {
        if (!sp.pin.tool.empty()) tools.push_back(sp.pin.tool);
      }
      if (!tools.empty()) host.set_pinned_tools((now ? *now : *s).root, std::move(tools));
    }
    if (prompt_name == "composer" && !desk.cfg.test_command.empty()) host.want_whole_test();
    if (feature_ticket && attempt == 1 && !core::contains(task, "fails after") && !core::contains(task, "fail:")) {
      host.set_prewrite_green(true);
    }
    if (approve_now) host.set_approve_now(approve_now);
    auto res = desk.runner().run(spec, host);
    if (host.approved_in_run()) {
      // A later attempt starts from the card and the access the approval gave.
      context = context_for(desk, Role::Worker, block, focus_task);
      api_access = ApiAccess::Full;
      api_note = files_only ? "--- the card of this block\nchanged and approved in this ticket: bring the files of the block in line with it.\n"
                 : imported ? imported_unfrozen_note
                          : "--- api/ of this block\nunfrozen by a change approved in this ticket: bring it in line with the card "
                            "(add or change exactly what the card names, keep every other declaration), then the impl. Report "
                            "api=changed.\n";
    }
    if (host.api_written()) {
      if (api_access == ApiAccess::ValuesOnly) {
        // Only values changed (the tool refused anything else): the contract holds, so the
        // frozen hash follows the file and check reports no D05.
        if (auto s2 = desk.schema()) {
          auto h = index::block_api_hash(index::collect_code_files(*s2), block);
          if (!h.empty()) (void)index::StateStore(desk.root).freeze_api(block, h);
        }
        out.api_note = "constants tuned or added, declarations unchanged (re-frozen)";
      } else if (api_access == ApiAccess::Imported) {
        // The public part held (the tool refused anything else); a frozen block keeps being frozen
        // with the new text, a block never frozen stays so.
        bool refrozen = false;
        auto st = index::StateStore(desk.root).load();
        if (auto s2 = desk.schema(); s2 && st && st->frozen_api.contains(block)) {
          auto h = index::block_api_hash(index::collect_code_files(*s2), block);
          refrozen = !h.empty() && index::StateStore(desk.root).freeze_api(block, h).has_value();
        }
        out.api_note = b->kind == core::BlockKind::Entry
                           ? std::string("files of the entry block changed (no block builds on its public names)")
                           : std::string("headers changed in their private part, constants or includes; public declarations unchanged") +
                                 (refrozen ? " (re-frozen)" : "");
      } else if (desk.cfg.auto_approve) {
        // auto_approve: the human left approvals to the program, so it also freezes the api it
        // approved, now in line with the card; no command is left for a client to run (ADR 0029).
        bool frozen = false;
        if (auto s2 = desk.schema()) {
          auto h = index::block_api_hash(index::collect_code_files(*s2), block);
          frozen = !h.empty() && index::StateStore(desk.root).freeze_api(block, h).has_value();
        }
        out.api_note = frozen ? "changed to the card and frozen (auto_approve)" : "changed to the card";
      } else {
        out.api_note = "changed to the card; a human freezes it with `karkas approve api " + block + "` (not a step of an agent or client)";
      }
    }
    out.tokens += res.tokens;
    out.cost += res.cost;
    out.attempts = attempt;
    out.tier = tier;
    out.reads.insert(out.reads.end(), res.reads.begin(), res.reads.end());
    if (res.outcome == "cancelled") {
      // Stopped by the user (ADR 0019): no retry, no escalation.
      out.status = "cancelled";
      out.cause = "stopped by the user";
      desk.trail(tid, level_entry(level, "worker",
                             {{"at", block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", "cancelled"}}));
      return out;
    }
    std::string status = "failed";
    json rep;
    if (res.terminal_tool == "report") {
      rep = json::parse(res.terminal_input, nullptr, false);
      if (rep.is_object()) {
        status = rep.value("status", "failed");
        out.cause = sget(rep, "cause");
        out.fix = sget(rep, "fix");
        out.files = sget(rep, "files");
        out.tests = sget(rep, "tests");
        out.api = sget(rep, "api");
        out.left = read_left(rep);
        auto prop = normalize_block_proposal(sget(rep, "proposal"), block);
        if (!prop.empty()) {
          auto d = parse_diff(prop);
          if (d) {
            out.proposal.clear();
            for (const auto& l : *d) out.proposal.push_back(std::string(1, l.op) + " " + l.text);
          } else {
            // Keep the reason the proposal was rejected so the caller can tell the human
            // (a worker often sends a unified diff of api/ instead of a KSL card diff).
            out.proposal_error = d.error().message;
          }
        }
      }
    } else {
      out.cause = res.outcome + (res.error.empty() ? "" : ": " + res.error);
    }
    // Tests matter more than words (11.3): "fixed" with failing tests is not fixed. An imported block's
    // files are compiled here; the project's full build and tests run in the ticket (ADR 0028).
    if (status == "fixed" || status == "done") {
      auto sources = imported ? own_sources(*b) : std::vector<std::string>{};
      auto tr = !sources.empty() ? desk.tests->compile_check(sources) : desk.tests->build_and_test({block});
      out.tests_ok = tr && tr->ok;
      out.test_text = tr ? tr->text : tr.error().message;
      // The block is whole and only what was broken before the ticket fails: its part is done (docs/adr/0085).
      if (!out.tests_ok && tr && before.known && block_ok(*tr, block) && regressions(*s, before, *tr).empty()) {
        out.tests_ok = true;
        out.test_text = block + " builds and its tests pass; what still fails was broken before the ticket: " +
                        core::join(tr->broken.empty() ? std::vector<std::string>{"tests of other blocks"} : tr->broken, ", ") + "\n";
      }
      // A project test of no block fails: it may check the behaviour this ticket changes on purpose. No worker
      // may change it, so the behaviour tester looks at it once instead of the worker going up the tiers
      // (bugs.txt 26: T-0003 of ~/.config/hypr, a test that expected the old workspace number).
      if (!out.tests_ok && tr && tr->build_ok && imported && !tid.empty() && !stale_test_asked) {
        if (auto stale = tests_of_no_block(*s, desk.cfg.test_dir, out.test_text); !stale.empty()) {
          stale_test_asked = true;
          desk.say(fmt::format("worker {}: the project's tests {} fail after its change; they belong to no block: the tester looks at them",
                          block, core::join(stale, " ")));
          std::string what = fmt::format(
              "The worker of {} made this change for the ticket:\n{}\nThe task of the block: {}\nAfter it the project's "
              "tests {} fail. They belong to no block, so no worker may change them:\n{}\nRead the tests and the changed "
              "code. If a test checks the old behaviour that this task changes on purpose, update it to the new behaviour "
              "and keep everything else it checks; check behaviour where you can, not the exact text of a source line. "
              "If the change broke what a test checks, leave the test as it is and report failed with the cause. Run "
              "test() and report done when it passes.",
              block, shorten(out.fix.empty() ? out.cause : out.fix, 600), shorten(task, 600), core::join(stale, " "),
              shorten(out.test_text, 1500));
          auto bt = run_behavior_tester(desk, block, tid, what);
          out.tokens += bt.tokens;
          out.cost += bt.cost;
          desk.trail(tid, level_entry(level, "tester", {{"at", block}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
          if (bt.status == "cancelled") {
            out.status = "cancelled";
            out.cause = "stopped by the user";
            return out;
          }
          auto tr2 = !sources.empty() ? desk.tests->compile_check(sources) : desk.tests->build_and_test({block});
          out.tests_ok = tr2 && tr2->ok;
          out.test_text = tr2 ? tr2->text : tr2.error().message;
          if (out.tests_ok) {
            out.tests = fmt::format("the project's tests {} checked the old behaviour; the tester updated them ({})",
                                    core::join(stale, " "), shorten(bt.fix.empty() ? bt.cause : bt.fix, 200));
          } else if (!bt.cause.empty()) {
            history += fmt::format("tester of the failing project tests ({}): {}\n", bt.status, shorten(bt.cause, 300));
          }
        }
      }
      if (!out.tests_ok) {
        status = "failed";
        out.cause = "tests fail after the report: " + shorten(out.test_text, 160);
      }
    }
    desk.trail(tid, level_entry(level, "worker",
                           {{"at", block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", status}}));
    out.status = status;
    if (status == "fixed" || status == "done" || status == "not_here" || status == "needs_contract_change" ||
        status == "needs_info" || status == "needs_tester") {
      return out;
    }
    ++at_tier;
    history += fmt::format("attempt {} ({}): cause={} fix={} -> {}\n", attempt, tier, shorten(out.cause, 120),
                           shorten(out.fix, 120), shorten(out.test_text.empty() ? res.outcome : out.test_text, 160));
    bool exhausted = res.outcome == "budget" || res.outcome == "max_steps" || res.outcome == "timeout";
    if (exhausted && res.terminal_tool != "report") {  // said in the summary: the files it wrote make the block look finished (ADR 0090)
      out.cause = fmt::format("its run ended on a limit ({}) before its report: look through what it wrote, parts may be missing", res.outcome);
    }
    if (at_tier >= desk.cfg.attempts_before_escalation || exhausted) {
      auto nt = next_tier(desk.cfg, tier);
      if (nt.empty() || desk.cfg.tier(nt) == nullptr) {
        out.status = "escalated";
        return out;
      }
      desk.say(fmt::format("worker {}: escalating {} -> {}", block, tier, nt));
      tier = nt;
      at_tier = 0;
    }
  }
  out.status = "escalated";
  return out;
}

}  // namespace

LeafOutcome run_worker(Desk& desk, const std::string& block, const std::string& tid, const std::string& task,
                       const std::string& difficulty, const std::string& prompt_name, const std::string& fixed_tier,
                       const LeafToolHost::ApproveNow& approve_now, const Baseline& before) {
  auto code = [&] {
    auto s = desk.schema();
    return s ? index::block_code_hash(index::collect_code_files(*s), block) : std::string();
  };
  const auto was = code();
  auto out = work_on_leaf(desk, block, tid, task, difficulty, prompt_name, fixed_tier, approve_now, before);
  // Files that were changed and not finished make a block look written: it is marked until a worker reports it done, its
  // ticket closes or a human confirms it (docs/adr/0091).
  index::StateStore store(desk.root);
  std::lock_guard lk(desk.mu);
  if (out.status == "done" || out.status == "fixed") {
    clear_unfinished(desk, [&](const std::string& b, const std::string&) { return b == block; });
  } else if ((out.status == "failed" || out.status == "escalated") && code() != was) {
    (void)store.mark_review(block, fmt::format("{}{}: {}", index::kUnfinished, tid.empty() ? "" : " (" + tid + ")",
                                               out.cause.empty() ? "its run changed the files and ended without a report" : shorten(out.cause, 200)));
  }
  return out;
}

void clear_unfinished(Desk& desk, const std::function<bool(const std::string& block, const std::string& reason)>& which) {
  index::StateStore store(desk.root);
  std::lock_guard lk(desk.mu);
  auto st = store.load();
  if (!st) return;
  for (const auto& [b, reason] : st->review) {
    if (reason.starts_with(index::kUnfinished) && which(b, reason)) (void)store.clear_review(b);
  }
}

std::vector<std::pair<std::string, std::string>> read_left(const json& rep) {
  std::vector<std::pair<std::string, std::string>> out;
  if (!rep.contains("left") || !rep["left"].is_array()) return out;
  for (const auto& l : rep["left"]) {
    if (l.is_object() && !sget(l, "block").empty()) out.emplace_back(sget(l, "block"), sget(l, "what"));
  }
  return out;
}

}  // namespace kk::agents
