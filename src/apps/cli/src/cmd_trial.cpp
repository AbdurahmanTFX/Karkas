// karkas trial (docs/adr/0095): whether finding places by guarantees pays, measured so that it cannot be bent to the result.
// What costs money needs the sum a person allows with the command.
#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#include "app.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/trial_asked.hpp"
#include "kk/agents/trial_copies.hpp"
#include "kk/agents/trial_freeze.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/agents/trial_report.hpp"
#include "kk/agents/trial_runs.hpp"
#include "kk/agents/trial_sides.hpp"
#include "kk/agents/trial_tasks.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/project/config.hpp"
#include "spec.hpp"

namespace kk::cli {
namespace {

struct Options {
  std::string dir = ".", work;
  agents::TrialPlan plan;                                // of a new trial
  std::vector<std::string> sides = {"A", "B", "K", "K1"};  // of a new trial
  agents::TrialOptions run;
  std::string stage, why;
  bool again = false;
};

void ok(const VoidResult& r) {
  if (!r) die(r.error().message);
}
template <class T>
T got(Result<T> r) {
  if (!r) die(r.error().message);
  return std::move(*r);
}

// A step that comes before what it rests on is closed could be bent to what came out since.
fs::path after(const Options& o, const char* stage) {
  const auto dir = base::normalize(o.dir);
  ok(agents::expect_frozen(dir, stage));
  if (const auto wrong = agents::not_as_announced(dir, KARKAS_VERSION); !wrong.empty()) {
    die(base::join(wrong, "\n") + "\nkarkas trial announce writes both anew; then say why: karkas trial deviate prereg \"why\"");
  }
  return dir;
}

fs::path work_of(const Options& o, const agents::TrialPlan& plan) {
  // Not inside of the trial: its tasks and checks would lie beside the copy of a side.
  const auto work = o.work.empty() ? fs::temp_directory_path() / "karkas-trial" / plan.name : base::normalize(o.work);
  std::error_code ec;
  fs::create_directories(work, ec);
  return work;
}

project::Config config() {
  auto cfg = project::load_config(fs::current_path());
  if (!cfg) die(cfg.error().str());
  return std::move(*cfg);
}

std::string told(const agents::TrialAsking& a) {
  std::string out = fmt::format("{} asked, ${:.4f}\n", a.asked, a.usd);
  for (const auto& f : a.failed) out += "  " + f + "\n";
  if (!a.stopped.empty()) out += "stopped: " + a.stopped + "\n";
  return out;
}

void ask_engine(App& app, const fs::path& dir, double allowed, Result<agents::TrialAsking> (*step)(const fs::path&, const agents::FindTask&, double)) {
  app.project_opt = (dir / "base").string();
  const auto e = engine(app);
  std::cout << told(got(step(dir, [&](const agents::FindingOptions& f) { return e->look(f); }, allowed)));
}

// What is closed, and what comes next.
std::string state(const fs::path& dir) {
  std::error_code ec;
  const auto there = [&](const char* name) { return fs::exists(dir / name, ec); };
  if (!there("trial.json")) return "nothing is announced yet: karkas trial announce --name N --repository DIR --base COMMIT --last COMMIT --check \"command\"\n";
  std::string out;
  for (const auto& s : agents::trial_stages()) out += fmt::format("{:<10} {}\n", s, agents::is_frozen(dir, s) ? "closed" : "open");
  for (const auto& c : agents::changed_since(dir)) out += "  " + c + "\n";
  const auto closed = [&](const char* s) { return agents::is_frozen(dir, s); };
  std::string next;
  if (!closed("prereg")) next = "read PREREG.md, correct trial.json (karkas trial announce writes the text anew), then karkas trial freeze prereg";
  else if (!closed("cards") && !there("base")) next = "karkas trial base";
  else if (!closed("cards") && !there("cards")) next = "in base/: karkas import, karkas spec mark (--dry-run says the price); then karkas trial cards";
  else if (!closed("cards")) next = "karkas trial freeze cards";
  else if (!there("tasks.json")) next = "karkas trial tasks";
  else if (!closed("selection")) next = "read tasks.json and selection.md, write the texts that say too little anew, karkas trial check, karkas trial known; then karkas trial freeze selection";
  else if (!there("formulas.json")) next = "karkas trial formulas --allow-usd N";
  else if (!closed("formulas")) next = "karkas trial freeze formulas";
  else if (!there("navigation.json")) next = "karkas trial search";
  else next = "karkas trial estimate, run --rehearsal, run, causes, report";
  return out + "next: " + next + "\n";
}

void checked(const Options& o) {
  const auto dir = after(o, "cards");
  if (agents::is_frozen(dir, "selection")) die("the tasks are closed already: checking them now would change them");
  const auto plan = got(agents::load_plan(dir));
  auto tasks = got(agents::load_tasks(dir));
  const auto work = work_of(o, plan);
  int whole = 0;
  for (auto& t : tasks) {
    if (!o.run.tasks.empty() && std::ranges::find(o.run.tasks, t.id) == o.run.tasks.end()) continue;
    t.only_search = got(agents::wrong_with_check(plan, dir, t, work));
    whole += t.only_search.empty() ? 1 : 0;
    std::cout << fmt::format("{} {}: {}\n", t.id, t.title, t.only_search.empty() ? "the check fails before and passes after" : "for the search only: " + t.only_search) << std::flush;
    ok(agents::save_tasks(dir, tasks));  // each one may take minutes
  }
  std::cout << fmt::format("{} tasks have a check that proves something\n", whole);
}

void run(App& app, Options& o) {
  const auto dir = after(o, "formulas");
  setup_logging(app, {}, false);
  stop_gently();
  o.run.karkas = base::self_executable();
  o.run.work = work_of(o, got(agents::load_plan(dir)));
  o.run.say = [](const std::string& m) { std::cerr << m << "\n"; };
  const auto r = got(agents::run_trial(dir, o.run, config()));
  std::cout << fmt::format("{} runs, ${:.2f}\n", r.runs.size(), r.usd);
  if (r.left > 0) std::cout << fmt::format("{} left: {}\n", r.left, r.stopped);
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* trial = cli.add_subcommand("trial", "measure on real tasks whether finding places by guarantees pays: announced and closed by sums first, then run");
  trial->require_subcommand(1);
  static Options o;
  trial->add_option("--dir", o.dir, "the folder of the trial (default: this one)");

  auto* s = trial->add_subcommand("state", "what is closed, what comes next");
  s->callback([] { std::cout << state(base::normalize(o.dir)); });

  auto* a = trial->add_subcommand("announce", "write trial.json (when there is none), PREREG.md and prompts/");
  a->add_option("--name", o.plan.name, "of the repository, as people call it");
  a->add_option("--repository", o.plan.repository, "its folder");
  a->add_option("--base", o.plan.base, "the commit the cards are written for");
  a->add_option("--last", o.plan.last, "tasks are the commits after the base up to this one");
  a->add_option("--check", o.plan.check, "builds a copy and runs its tests");
  a->add_option("--sides", o.sides, "A,B,G,K,K1 (default A,B,K,K1)")->delimiter(',');
  a->add_option("--model", o.plan.model, "of every side (default sonnet); others per side in trial.json");
  a->add_option("--auth", o.plan.auth, "api | subscription")->check(CLI::IsMember({"api", "subscription"}));
  a->callback([] {
    const auto dir = base::normalize(o.dir);
    std::error_code ec;
    if (agents::is_frozen(dir, "prereg") && agents::not_as_announced(dir, KARKAS_VERSION).empty()) die("it is announced and closed already");
    if (!fs::exists(dir / "trial.json", ec)) {
      if (!o.plan.repository.empty()) o.plan.repository = base::normalize(o.plan.repository).string();
      for (const auto& name : o.sides) o.plan.sides.push_back({.name = name});
      ok(agents::save_plan(dir, o.plan));
    }
    ok(agents::announce(dir, KARKAS_VERSION));
    const auto wrong = agents::wrong_with(got(agents::load_plan(dir)));
    for (const auto& w : wrong) std::cout << "trial.json, " << w << "\n";
    std::cout << state(dir);
  });

  auto* f = trial->add_subcommand("freeze", "close a stage by the sums of its files");
  f->add_option("stage", o.stage, "prereg | cards | selection | formulas")->required()->check(CLI::IsMember(agents::trial_stages()));
  f->callback([] {
    const auto dir = base::normalize(o.dir);
    if (o.stage == "prereg") {
      auto wrong = agents::wrong_with(got(agents::load_plan(dir)));
      std::ranges::move(agents::not_as_announced(dir, KARKAS_VERSION), std::back_inserter(wrong));
      if (!wrong.empty()) die(base::join(wrong, "\n"));
    }
    ok(agents::freeze(dir, o.stage));
    std::cout << state(dir);
  });

  auto* d = trial->add_subcommand("deviate", "a closed stage had to change: say why, it is written down and closed again");
  d->add_option("stage", o.stage, "prereg | cards | selection | formulas")->required()->check(CLI::IsMember(agents::trial_stages()));
  d->add_option("why", o.why, "the reason")->required();
  d->callback([] {
    ok(agents::deviate(base::normalize(o.dir), o.stage, o.why));
    std::cout << state(base::normalize(o.dir));
  });

  auto* b = trial->add_subcommand("base", "the repository at the base commit in base/: the cards are written there");
  b->callback([] {
    const auto dir = after(o, "prereg");
    const auto plan = got(agents::load_plan(dir));
    ok(agents::copy_at(plan.repository, plan.base, dir / "base"));
    std::cout << state(dir);
  });

  auto* c = trial->add_subcommand("cards", "take the cards out of base/ with what they cost, before anybody saw the tasks");
  c->callback([] {
    const auto dir = after(o, "prereg");
    ok(agents::take_cards(dir));
    std::cout << state(dir);
  });

  auto* t = trial->add_subcommand("tasks", "choose the tasks by the announced rule: tasks.json, selection.md");
  t->add_flag("--again", o.again, "anew: tasks.json, with what was written into it, is lost");
  t->callback([] {
    const auto dir = after(o, "cards");
    std::error_code ec;
    if (agents::is_frozen(dir, "selection")) die("the tasks are closed already");
    if (fs::exists(dir / "tasks.json", ec) && !o.again) die("tasks.json is there already; --again chooses anew and loses what was written into it");
    const auto plan = got(agents::load_plan(dir));
    auto idx = open_index(dir / "base");
    const auto chosen = got(agents::choose_tasks(plan, open_book(*idx)->assembly(), *analyzer()));
    fs::remove(dir / "known.json", ec);  // it speaks of other tasks
    ok(agents::save_tasks(dir, chosen.tasks));
    ok(base::write_file(dir / "selection.md", agents::to_markdown(plan, chosen)));
    std::cout << fmt::format("{} tasks, {} commits left out (selection.md says why)\n", chosen.tasks.size(), chosen.skipped.size());
    if (static_cast<int>(chosen.tasks.size()) < plan.tasks_least) std::cout << fmt::format("fewer than the announced {}: the report will say so\n", plan.tasks_least);
    std::cout << state(dir);
  });

  auto tasks_option = [](CLI::App* x) { x->add_option("--tasks", o.run.tasks, "only these: t01,t02")->delimiter(','); };
  auto work_option = [](CLI::App* x) { x->add_option("--work", o.work, "where the copies go (default: the temporary folder of the system); not inside of the trial"); };
  auto sum_option = [](CLI::App* x) { x->add_option("--allow-usd", o.run.allowed_usd, "what may be spent; nothing is asked without it")->required()->check(CLI::NonNegativeNumber); };

  auto* k = trial->add_subcommand("check", "run the hidden check of every task before and after its commit: one that proves nothing is for the search only");
  tasks_option(k);
  work_option(k);
  k->callback([] { checked(o); });

  auto* w = trial->add_subcommand("known", "ask the model without the code what the repository defines and how the tasks were solved");
  sum_option(w);
  work_option(w);
  w->callback([] {
    const auto dir = after(o, "cards");
    if (agents::is_frozen(dir, "selection")) die("the tasks are closed already");
    const auto plan = got(agents::load_plan(dir));
    const auto cfg = config();
    const auto empty = work_of(o, plan) / "empty";
    std::error_code ec;
    fs::create_directories(empty, ec);
    auto idx = open_index(dir / "base");
    std::cout << told(got(agents::ask_known(dir, open_book(*idx)->graph(), [&](const std::string& q) { return agents::ask_alone(plan, q, empty, cfg); }, o.run.allowed_usd)));
  });

  auto* m = trial->add_subcommand("formulas", "say the tasks in the words of the project; the translator sees neither code nor cards");
  sum_option(m);
  m->callback([&app] { ask_engine(app, after(o, "selection"), o.run.allowed_usd, agents::say_tasks); });

  auto* n = trial->add_subcommand("search", "the search over the formulas of the tasks by every announced profile; no model");
  n->callback([] {
    const auto dir = after(o, "formulas");
    auto idx = open_index(dir / "base");
    ok(agents::search_tasks(dir, *open_book(*idx)));
    std::cout << "written: " << (dir / "navigation.json").string() << "\n" << state(dir);
  });

  auto* u = trial->add_subcommand("causes", "of every bug: a model reads the first places the search gave and names the cause");
  sum_option(u);
  u->callback([&app] { ask_engine(app, after(o, "formulas"), o.run.allowed_usd, agents::name_causes); });

  auto run_options = [&](CLI::App* x) {
    tasks_option(x);
    x->add_option("--sides", o.run.sides, "only these: A,K")->delimiter(',');
    x->add_option("--reps", o.run.reps, "so many of each (default: as announced)");
    x->add_flag("--rehearsal", o.run.rehearsal, "two tasks, one run of each side, to see that all of them work and what they take; the numbers count nowhere");
  };
  auto* e = trial->add_subcommand("estimate", "what the runs that are left would cost");
  run_options(e);
  e->callback([] { std::cout << agents::to_text(got(agents::bill_of(base::normalize(o.dir), o.run))); });

  auto* r = trial->add_subcommand("run", "the whole runs: every task by every side, judged by the hidden check; what is there is not repeated");
  run_options(r);
  sum_option(r);
  work_option(r);
  r->add_flag("--keep", o.run.keep, "the copies stay");
  r->callback([&app] { run(app, o); });

  auto* p = trial->add_subcommand("report", "REPORT.md: the thresholds, the search, the runs, what the cards cost, what it does not say");
  p->callback([] {
    const auto dir = base::normalize(o.dir);
    const auto x = got(agents::report_of(dir));
    ok(base::write_file(dir / "REPORT.md", x.text));
    for (const auto& v : x.gate) std::cout << fmt::format("{:<8} {}: {}, wanted {}\n", !v.holds ? "?" : *v.holds ? "reached" : "missed", v.what, v.got, v.wanted);
    std::cout << "written: " << (dir / "REPORT.md").string() << "\n";
  });
});

}  // namespace
}  // namespace kk::cli
