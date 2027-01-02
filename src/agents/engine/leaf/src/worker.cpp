#include "kk/agents/worker.hpp"

#include <chrono>
#include <fmt/format.h>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/marking.hpp"
#include "kk/agents/router.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/worker_api.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The source files of an imported block's card (headers are compiled through them).
std::vector<std::string> own_sources(const project::Block& b) {
  std::vector<std::string> out;
  for (const auto& f : b.file_list()) {
    fs::path p(f);
    if (project::language_of(p) != nullptr && project::language_of(p)->id == "cpp" && !project::is_interface_file(p)) out.push_back(f);
  }
  return out;
}

// The attempts of one worker at its block, from the tier that is enough for the task up to the strongest one.
class WorkerRun {
 public:
  WorkerRun(Desk& desk, const WorkerJob& job, project::Schema schema, const project::Block& card)
      : desk_(desk), job_(job), s_(std::move(schema)), card_(card), level_(project::trail_level(job.block)) {}

  LeafOutcome run() {
    choose_tier();
    prepare();
    for (int attempt = 1; attempt <= 12; ++attempt) {
      // The context shows the block's files: a retry sees them as the last attempt left them, not as they were
      // before it (bugs.txt 27: the retry of workspaces.profiles was shown the old notify_profile).
      if (attempt > 1) context_ = context_for(desk_, Role::Worker, job_.block, job_.task);
      const auto res = session(attempt);
      if (res.outcome == "cancelled") {
        // Stopped by the user (ADR 0019): no retry, no escalation.
        trail("worker", tier_, attempt, "cancelled");
        return stopped();
      }
      std::string status = take_report(res);
      // Tests matter more than words (11.3): "fixed" with failing tests is not fixed.
      if (status == "fixed" || status == "done") {
        if (!check()) return stopped();
        if (!out_.tests_ok) {
          status = "failed";
          out_.cause = ended_.empty() ? "tests fail after the report: " + shorten(out_.test_text, 160) : ended_;
        }
      }
      trail("worker", tier_, attempt, status);
      out_.status = status;
      if (status == "fixed" || status == "done" || status == "not_here" || status == "needs_contract_change" ||
          status == "needs_info" || status == "needs_tester") {
        return out_;
      }
      history_ += fmt::format("attempt {} ({}): cause={} fix={} -> {}\n", attempt, tier_, shorten(out_.cause, 120),
                              shorten(out_.fix, 120), shorten(out_.test_text.empty() ? res.outcome : out_.test_text, 160));
      if (!again(res)) break;
    }
    out_.status = "escalated";
    return out_;
  }

 private:
  // The tier the job names, a pin of the human, or the router's choice for the block and the difficulty (11.2).
  void choose_tier() {
    tier_ = job_.tier;
    std::string reason;
    if (auto p = desk_.cfg.pin(job_.block, "worker"); tier_.empty() && !p.tier.empty()) {
      tier_ = p.tier;
      reason = "pinned by " + p.by;
    }
    if (tier_.empty()) {
      std::lock_guard lk(desk_.mu);
      // Self-tuning statistics: first-attempt cheap worker runs of the same bucket.
      const auto rt = route_block(s_, desk_.idx->snapshot(), desk_.idx->runs(), job_.block, job_.difficulty, desk_.cfg);
      reason = rt.reason;
      tier_ = desk_.tier_for("worker", rt.tier);
    }
    desk_.say(fmt::format("worker {}: tier {} ({})", job_.block, tier_, reason.empty() ? "fixed" : reason));
  }

  // What stays the same from attempt to attempt: the prompt, the access to the own api/, who uses the block.
  void prepare() {
    const auto& name = job_.prompt;
    std::string prompt = name;
    if (name == "worker" && imported_) {
      prompt = "worker_imported";
    } else if (files_only_ && (name == "worker" || name == "composer")) {
      prompt = name + "_files";
    }
    system_ = desk_.prompt(prompt, {{"block", job_.block}});
    // The focus of the context is what the plan asks of this block (its why names the functions in the
    // orchestrator's words); the ticket's prose would match plain words like "ships" (ADR 0029).
    context_ = context_for(desk_, Role::Worker, job_.block, job_.task);
    api_ = own_api(desk_, s_, card_, job_.ticket, name == "worker" && !files_only_);
    if (const auto users = Sandbox(s_, job_.block, Role::Worker).user_blocks(); !users.empty()) {
      const char* how = files_only_ ? "their files are readable as <block>:<file>"
                        : imported_ ? "their headers are readable under their paths"
                                    : "their api/ is readable as <block>:api/<file>";
      users_note_ = fmt::format("--- blocks that use this block ({})\n{}\n", project::in_own_folders(how, s_.project.dirs), base::join(users, ", "));
    }
  }

  // One session of the agent over the block.
  AgentResult session(int attempt) {
    std::string task_text;
    bool feature_ticket = false, bug_ticket = false;
    if (!job_.ticket.empty()) {
      if (auto t = desk_.tickets.load(job_.ticket)) {
        task_text += project::path_view(*t, job_.block) + "\n";
        feature_ticket = t->kind.value == "feature";
        bug_ticket = t->kind.value == "bug";
      }
    }
    // A run that was ended before its end is not on record: what it said until then is here (docs/adr/0100).
    task_text += api_.note + users_note_ + "--- task\n" + job_.task + "\n--- last build/test\n" + (ended_.empty() ? desk_.last_tests(job_.block) : out_.test_text);
    if (!history_.empty()) task_text += "--- previous attempts (do not repeat them)\n" + history_;
    AgentSpec spec;
    spec.role = Role::Worker;
    spec.role_name = job_.prompt;
    spec.block = job_.block;
    spec.ticket = job_.ticket;
    spec.tier = tier_;
    spec.attempt = attempt;
    spec.system_text = system_;
    spec.context_text = context_;
    spec.task_text = task_text;
    spec.max_steps = desk_.cfg.max_steps_worker;
    spec.max_tokens = desk_.cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(desk_.cfg.run_timeout_s);
    // The card as it is now: an approval in an earlier attempt may have given the block new files.
    const auto fresh = desk_.schema();
    const auto& now = fresh ? *fresh : s_;
    Sandbox sandbox(now, job_.block, Role::Worker);
    sandbox.set_api_access(api_.access);
    sandbox.keep(job_.keep);
    LeafToolHost host(std::move(sandbox), Role::Worker, *desk_.tests, {job_.block});
    std::vector<std::string> tools;  // the project commands pinned for this block (docs/adr/0068)
    for (const auto& sp : project::pins_for(now, job_.block)) {
      if (!sp.pin.tool.empty()) tools.push_back(sp.pin.tool);
    }
    if (!tools.empty()) host.set_pinned_tools(now.root, std::move(tools));
    if (job_.prompt == "composer" && !desk_.cfg.test_command.empty()) host.want_whole_test();
    if (bug_ticket) host.want_whole_repair();
    if (feature_ticket && attempt == 1 && !base::contains(job_.task, "fails after") && !base::contains(job_.task, "fail:")) {
      host.set_prewrite_green(true);
    }
    if (job_.approve_now) host.set_approve_now(job_.approve_now);
    if (const auto* b = now.find(job_.block); b != nullptr && !b->gives.empty() && desk_.cfg.spec.worker_says) {
      host.set_formulas([this](const json& said) { return take_formulas(desk_, {job_.block}, said); });
    }

    auto res = desk_.run(spec, host);
    if (host.approved_in_run()) {
      // A later attempt starts from the card and the access the approval gave.
      context_ = context_for(desk_, Role::Worker, job_.block, job_.task);
      api_ = {ApiAccess::Full, project::in_own_folders(approved_api_note(card_, files_only_), s_.project.dirs)};
    }
    if (host.api_written()) out_.api_note = settle_own_api(desk_, card_, api_.access);
    for (const auto& gone : host.removed()) desk_.note(job_.ticket, job_.block + ": " + gone);
    out_.tokens += res.tokens;
    out_.cost += res.cost;
    out_.attempts = attempt;
    out_.tier = tier_;
    out_.reads.insert(out_.reads.end(), res.reads.begin(), res.reads.end());
    return res;
  }

  // What the agent says it did; returns the status of its report ("failed" when the run ended without one).
  std::string take_report(const AgentResult& res) {
    if (res.terminal_tool != "report") {
      out_.cause = res.outcome + (res.error.empty() ? "" : ": " + res.error);
      return "failed";
    }
    const auto rep = json::parse(res.terminal_input, nullptr, false);
    if (!rep.is_object()) return "failed";
    out_.cause = sget(rep, "cause");
    out_.fix = sget(rep, "fix");
    out_.files = sget(rep, "files");
    out_.tests = sget(rep, "tests");
    out_.api = sget(rep, "api");
    out_.left = read_left(rep);
    if (const auto prop = edit::normalize_block_proposal(sget(rep, "proposal"), job_.block); !prop.empty()) {
      if (auto d = edit::parse_diff(prop)) {
        out_.proposal.clear();
        for (const auto& l : *d) out_.proposal.push_back(std::string(1, l.op) + " " + l.text);
      } else {
        // Keep the reason the proposal was rejected so the caller can tell the human
        // (a worker often sends a unified diff of api/ instead of a KSL card diff).
        out_.proposal_error = d.error().message;
      }
    }
    return rep.value("status", "failed");
  }

  // An imported block's files are compiled here; the project's full build and tests run in the ticket (ADR 0028).
  Result<build::TestRun> build_and_test() {
    const auto sources = imported_ ? own_sources(card_) : std::vector<std::string>{};
    auto tr = !sources.empty() ? desk_.tests->compile_check(sources) : desk_.tests->build_and_test({job_.block});
    out_.tests_ok = tr && tr->ok;
    out_.test_text = tr ? tr->text : tr.error().message;
    ended_ = tr && !tr->cut.empty() ? fmt::format("the {} did not end after the report: {}", tr->build_ok ? "tests" : "build", tr->cut) : std::string();
    return tr;
  }

  // Builds and tests what was reported done. False: the user stopped it.
  bool check() {
    const auto tr = build_and_test();
    if (out_.tests_ok) return true;
    if (base::cancel_requested()) return false;
    if (!tr) return true;
    if (!ended_.empty()) {
      // All tests ran, not those of this block, and before the ticket they did not end either: its part is done, and nobody checked it.
      if (job_.before.cut.empty() || tr->alone) return true;
      out_.tests_ok = true;
      out_.test_text = fmt::format("not checked by itself: the {} did not end ({}), before the ticket neither\n", tr->build_ok ? "tests" : "build", tr->cut);
      return true;
    }
    // The block is whole and only what was broken before the ticket fails: its part is done (docs/adr/0085).
    if (job_.before.known && build::block_ok(*tr, job_.block) && build::regressions(s_, job_.before, *tr).empty()) {
      out_.tests_ok = true;
      out_.test_text = job_.block + " builds and its tests pass; what still fails was broken before the ticket: " +
                       base::join(tr->broken.empty() ? std::vector<std::string>{"tests of other blocks"} : tr->broken, ", ") + "\n";
      return true;
    }
    // Beside imported code nobody checks the project before a ticket, and its build stops for anybody's error. This block compiles, others do
    // not: that is no failure of its worker, and no stronger model could do more about it (bugs.txt 34).
    if (!job_.before.known && !tr->build_ok && beside_imported_ && build::block_ok(*tr, job_.block)) {
      out_.tests_ok = true;
      out_.test_text = fmt::format("{} compiles, and none of its tests ran: the project does not build for the errors of {}\n", job_.block, base::join(tr->broken, ", "));
      return true;
    }
    // A project test of no block fails: it may check the behaviour this ticket changes on purpose. No worker
    // may change it, so the behaviour tester looks at it once instead of the worker going up the tiers
    // (bugs.txt 26: T-0003 of ~/.config/hypr, a test that expected the old workspace number).
    if (!tr->build_ok || !imported_ || job_.ticket.empty() || stale_test_asked_) return true;
    const auto stale = tests_of_no_block(s_, desk_.cfg.test_dir, out_.test_text);
    return stale.empty() || renew_stale_tests(base::join(stale, " "));
  }

  // Once in a run: the tester decides whether the project's tests check the old behaviour. False: the user stopped it.
  bool renew_stale_tests(const std::string& stale) {
    stale_test_asked_ = true;
    desk_.say(fmt::format("worker {}: the project's tests {} fail after its change; they belong to no block: the tester looks at them",
                          job_.block, stale));
    const auto what = fmt::format(
        "The worker of {} made this change for the ticket:\n{}\nThe task of the block: {}\nAfter it the project's "
        "tests {} fail. They belong to no block, so no worker may change them:\n{}\nRead the tests and the changed "
        "code. If a test checks the old behaviour that this task changes on purpose, update it to the new behaviour "
        "and keep everything else it checks; check behaviour where you can, not the exact text of a source line. "
        "If the change broke what a test checks, leave the test as it is and report failed with the cause. Run "
        "test() and report done when it passes.",
        job_.block, shorten(out_.fix.empty() ? out_.cause : out_.fix, 600), shorten(job_.task, 600), stale, shorten(out_.test_text, 1500));
    const auto bt = run_behavior_tester(desk_, job_.block, job_.ticket, what);
    out_.tokens += bt.tokens;
    out_.cost += bt.cost;
    trail("tester", bt.tier, 1, bt.status);
    if (bt.status == "cancelled") return false;
    (void)build_and_test();
    if (out_.tests_ok) {
      out_.tests = fmt::format("the project's tests {} checked the old behaviour; the tester updated them ({})", stale,
                               shorten(bt.fix.empty() ? bt.cause : bt.fix, 200));
    } else if (!bt.cause.empty()) {
      history_ += fmt::format("tester of the failing project tests ({}): {}\n", bt.status, shorten(bt.cause, 300));
    }
    return true;
  }

  // After an attempt that failed: whether another one follows, and on which tier.
  bool again(const AgentResult& res) {
    ++at_tier_;
    const bool exhausted = res.outcome == "budget" || res.outcome == "max_steps" || res.outcome == "timeout";
    if (exhausted && res.terminal_tool != "report") {  // said in the summary: the files it wrote make the block look finished (ADR 0090)
      out_.cause = fmt::format("its run ended on a limit ({}) before its report: look through what it wrote, parts may be missing", res.outcome);
    }
    if (at_tier_ < desk_.cfg.attempts_before_escalation && !exhausted) return true;
    const auto stronger = next_tier(desk_.cfg, tier_);
    if (stronger.empty() || !desk_.cfg.role_tier(stronger)) return false;
    desk_.say(fmt::format("worker {}: escalating {} -> {}", job_.block, tier_, stronger));
    tier_ = stronger;
    at_tier_ = 0;
    return true;
  }

  void trail(const std::string& role, const std::string& tier, int attempt, const std::string& outcome) {
    desk_.trail(job_.ticket, level_entry(level_, role, {{"at", job_.block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", outcome}}));
  }

  LeafOutcome stopped() {
    out_.status = "cancelled";
    out_.cause = "stopped by the user";
    return out_;
  }

  Desk& desk_;
  const WorkerJob& job_;
  const project::Schema s_;     // as it was when the run began
  const project::Block card_;
  const int level_;          // of the block in the ticket's trail
  // An imported block: its files where they are, its headers' public part as the contract and the
  // project's own build as the check (ADR 0027).
  const bool imported_ = card_.external();
  const bool files_only_ = !imported_ && project::flat_block(s_.project, card_);
  const bool beside_imported_ = std::ranges::any_of(s_.blocks, [](const project::Block& b) { return b.external(); });
  std::string tier_;
  int at_tier_ = 0;                // attempts on this tier
  std::string system_, context_, users_note_;
  OwnApi api_;
  std::string history_;            // the attempts that failed, for the next one
  std::string ended_;              // the check of the last report did not end: why (docs/adr/0100)
  bool stale_test_asked_ = false;  // the tester looked at failing project tests of no block (bugs.txt 26)
  LeafOutcome out_;
};

LeafOutcome work_on_leaf(Desk& desk, const WorkerJob& job) {
  LeafOutcome refused;
  refused.status = "failed";
  auto s = desk.schema();
  if (!s) {
    refused.cause = s.error().message;
    return refused;
  }
  const auto* b = s->find(job.block);
  if (b == nullptr || !b->has_code()) {
    refused.cause = "not a leaf: " + job.block;
    return refused;
  }
  const project::Block card = *b;
  return WorkerRun(desk, job, std::move(*s), card).run();
}

}  // namespace

LeafOutcome run_worker(Desk& desk, const WorkerJob& job) {
  auto code = [&] {
    auto s = desk.schema();
    return s ? analysis::block_code_hash(analysis::collect_code_files(*s), job.block) : std::string();
  };
  const auto was = code();
  auto out = work_on_leaf(desk, job);
  // Files that were changed and not finished make a block look written: it is marked until a worker reports it done, its
  // ticket closes or a human confirms it (docs/adr/0091).
  project::StateStore store(desk.root);
  std::lock_guard lk(desk.mu);
  if (out.status == "done" || out.status == "fixed") {
    clear_unfinished(desk, [&](const std::string& b, const std::string&) { return b == job.block; });
  } else if ((out.status == "failed" || out.status == "escalated") && code() != was) {
    (void)store.mark_review(job.block, fmt::format("{}{}: {}", project::kUnfinished, job.ticket.empty() ? "" : " (" + job.ticket + ")",
                                                   out.cause.empty() ? "its run changed the files and ended without a report" : shorten(out.cause, 200)));
  }
  return out;
}

void clear_unfinished(Desk& desk, const std::function<bool(const std::string& block, const std::string& reason)>& which) {
  project::StateStore store(desk.root);
  std::lock_guard lk(desk.mu);
  auto st = store.load();
  if (!st) return;
  for (const auto& [b, reason] : st->review) {
    if (reason.starts_with(project::kUnfinished) && which(b, reason)) (void)store.clear_review(b);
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
