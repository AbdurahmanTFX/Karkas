#include "kk/agents/trial_runs.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/bench.hpp"
#include "kk/agents/trial_copies.hpp"
#include "kk/agents/trial_figures.hpp"
#include "kk/agents/trial_freeze.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/agents/trial_sides.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kRehearsed = 2;  // tasks

struct Cell {
  const TrialTask* task = nullptr;
  const TrialSide* side = nullptr;
  int rep = 1;
};

std::string today() {
  const auto tm = base::utc_tm(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
  return fmt::format("{:04}-{:02}-{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

std::string marker() {
  static std::mt19937_64 rng{std::random_device{}()};
  return fmt::format("{:016x}", rng());
}

std::string to_json(const TrialRun& r) {
  json tokens = json::object();
  for (const auto& [model, t] : r.tokens) tokens[model] = {{"input", t.input}, {"output", t.output}, {"cache_read", t.cache_read}, {"cache_write", t.cache_write}};
  const json j = {{"schema", "karkas.trial.run/1"}, {"task", r.task},       {"side", r.side},       {"rep", r.rep},           {"date", r.date},       {"passed", r.passed},
                  {"invalid", r.invalid},           {"usd", r.usd},         {"seconds", r.seconds}, {"tokens", tokens},       {"turns", r.turns},     {"dispatched", r.dispatched},
                  {"seen", r.seen},                 {"tools", r.tools},     {"outside", r.outside}, {"changed", r.changed},   {"added", r.added},     {"check_tail", r.check_tail},
                  {"notes", r.notes}};
  return base::dump_json(j, 2) + "\n";
}

std::optional<TrialRun> run_of(const std::string& text) {
  const auto j = json::parse(text, nullptr, false);
  if (!j.is_object() || base::json_str(j, "schema") != "karkas.trial.run/1") return std::nullopt;
  try {
    TrialRun r;
    r.task = j.at("task");
    r.side = j.at("side");
    r.rep = j.at("rep");
    r.date = j.value("date", "");
    r.passed = j.at("passed");
    r.invalid = j.value("invalid", "");
    r.usd = j.at("usd");
    r.seconds = j.at("seconds");
    for (const auto& [model, t] : j.at("tokens").items()) {
      r.tokens[model] = {t.value("input", std::int64_t{0}), t.value("output", std::int64_t{0}), t.value("cache_read", std::int64_t{0}), t.value("cache_write", std::int64_t{0})};
    }
    r.turns = j.value("turns", 0);
    r.dispatched = j.value("dispatched", 0);
    r.seen = j.value("seen", 0);
    r.tools = j.value("tools", std::map<std::string, int>{});
    r.outside = j.value("outside", std::vector<std::string>{});
    r.changed = j.value("changed", std::vector<std::string>{});
    r.added = j.value("added", std::vector<std::string>{});
    r.check_tail = j.value("check_tail", "");
    r.notes = j.value("notes", std::vector<std::string>{});
    return r;
  } catch (const json::exception&) {
    return std::nullopt;
  }
}

fs::path folder(const fs::path& dir, bool rehearsal) { return dir / (rehearsal ? "rehearsal" : "runs"); }

// The runs that are asked for and not there yet, in the order of the seed.
struct Todo {
  std::vector<Cell> cells;
  int done = 0;
};
Result<Todo> todo(const fs::path& dir, const TrialPlan& plan, const std::vector<TrialTask>& tasks, const TrialOptions& o) {
  for (const auto& s : o.sides) {
    if (plan.side(s) == nullptr) return fail("trial", "the plan has no side " + s);
  }
  for (const auto& t : o.tasks) {
    if (std::ranges::find(tasks, t, &TrialTask::id) == tasks.end()) return fail("trial", "there is no task " + t);
  }
  const auto there = load_runs(dir, o.rehearsal);
  if (!there) return std::unexpected(there.error());
  std::set<std::string> done;
  for (const auto& r : *there) done.insert(r.name());
  auto wanted = [](const std::vector<std::string>& list, const std::string& x) { return list.empty() || std::ranges::find(list, x) != list.end(); };
  const int reps = o.rehearsal ? 1 : (o.reps > 0 ? o.reps : plan.reps);
  Todo out;
  std::size_t taken = 0;
  for (const auto& t : tasks) {
    if (!t.only_search.empty() || !wanted(o.tasks, t.id)) continue;
    if (o.rehearsal && o.tasks.empty() && ++taken > kRehearsed) break;
    for (const auto& s : plan.sides) {
      if (!wanted(o.sides, s.name)) continue;
      for (int rep = 1; rep <= reps; ++rep) {
        if (done.contains(TrialRun{.task = t.id, .side = s.name, .rep = rep}.name())) ++out.done;
        else out.cells.push_back({&t, &s, rep});
      }
    }
  }
  std::mt19937_64 rng(plan.seed);
  for (std::size_t i = out.cells.size(); i > 1; --i) std::swap(out.cells[i - 1], out.cells[rng() % i]);
  return out;
}

Result<std::map<std::string, std::string>> formulas(const fs::path& dir) {
  const auto text = base::read_file(dir / "formulas.json");
  if (!text) return std::unexpected(text.error());
  const auto j = json::parse(*text, nullptr, false);
  std::map<std::string, std::string> out;
  if (!j.is_object()) return fail("trial", "formulas.json is no object");
  for (const auto& q : j.value("questions", json::array())) out[base::json_text(q, "id")] = base::json_text(q, "formula");
  return out;
}

class Stand {
 public:
  Stand(fs::path dir, TrialPlan plan, const TrialOptions& o, const project::Config& cfg, std::map<std::string, std::string> formulas)
      : dir_(std::move(dir)), plan_(std::move(plan)), o_(o), cfg_(cfg), formulas_(std::move(formulas)) {}

  Result<TrialRun> run(const Cell& c) {
    TrialRun r{.task = c.task->id, .side = c.side->name, .rep = c.rep, .date = today()};
    SideStart s{.marker = marker(), .formula = {}, .copy = o_.work / r.name(), .aside = o_.work / (r.name() + ".side"), .karkas = o_.karkas};
    if (const auto it = formulas_.find(c.task->id); it != formulas_.end()) s.formula = it->second;
    const Folders folders{{s.copy, s.aside}, o_.keep};
    if (auto x = copy_at(plan_.repository, c.task->commit + "^", s.copy); !x) return std::unexpected(x.error());
    if (c.side->has_cards()) {
      if (auto x = lay_over(s.copy, dir_ / "cards"); !x) return std::unexpected(x.error());
      if (auto x = prepare(r, s, {o_.karkas.string(), "index", "--project", s.copy.string()}); !x) return std::unexpected(x.error());
    }
    if (!c.side->prepare.empty()) {
      if (auto x = prepare(r, s, base::shell_argv(c.side->prepare)); !x) return std::unexpected(x.error());
    }
    const auto argv = start_side(plan_, *c.side, *c.task, s, cfg_);
    if (!argv) return std::unexpected(argv.error());
    if (auto x = begin_work(s.copy); !x) return std::unexpected(x.error());
    if (auto x = work(r, s, *argv, *c.side); !x) return std::unexpected(x.error());
    if (!r.invalid.empty()) return r;
    const auto change = change_in(s.copy);
    if (!change) return std::unexpected(change.error());
    r.changed = change->changed;
    r.added = change->added;
    if (auto x = base::write_file(out(r, ".patch"), change->patch); !x) return std::unexpected(x.error());
    const auto check = hidden_check(plan_, dir_, *c.task, change->patch, o_.work);
    if (!check) return std::unexpected(check.error());
    r.passed = check->passed;
    if (!check->passed) r.check_tail = check->tail;
    return r;
  }

  // A run that does not count is kept under another name: it can be done again.
  VoidResult write(const TrialRun& r) const {
    if (r.invalid.empty()) return base::write_file(out(r, ".json"), to_json(r));
    int k = 1;
    while (fs::exists(out(r, fmt::format(".invalid-{}.json", k)))) ++k;
    return base::write_file(out(r, fmt::format(".invalid-{}.json", k)), to_json(r));
  }

 private:
  struct Folders {
    std::vector<fs::path> all;
    bool keep = false;
    ~Folders() {
      std::error_code ec;
      for (const auto& f : all) {
        if (!keep) fs::remove_all(f, ec);
      }
    }
  };

  [[nodiscard]] fs::path out(const TrialRun& r, const std::string& ending) const { return folder(dir_, o_.rehearsal) / (r.name() + ending); }

  VoidResult prepare(TrialRun& r, const SideStart& s, std::vector<std::string> argv) const {
    base::RunOptions ro;
    ro.argv = std::move(argv);
    ro.cwd = s.copy;
    ro.timeout = std::chrono::minutes(30);
    const auto x = base::run(ro);
    if (!x) return std::unexpected(x.error());
    if (!x->ok()) return fail("trial", fmt::format("{} could not be prepared: {}", r.name(), base::truncate_utf8(base::trim(x->output), 600)));
    r.notes.push_back(fmt::format("prepared in {:.0f} s", std::chrono::duration<double>(x->duration).count()));
    return {};
  }

  VoidResult work(TrialRun& r, const SideStart& s, const std::vector<std::string>& argv, const TrialSide& side) const {
    const auto x = base::run(start_options(plan_, argv, s.copy));
    if (!x) return std::unexpected(x.error());
    if (auto w = base::write_file(out(r, ".jsonl"), x->output); !w) return w;
    r.seconds = std::chrono::duration<double>(x->duration).count();
    BenchResult b;
    parse_claude_json(x->output, b);
    r.usd = b.cost_usd;
    r.turns = b.model_calls;
    r.tokens = b.tokens_by_model;
    if (r.tokens.empty()) r.tokens["?"] = {b.input_tokens, b.output_tokens, b.cache_read_tokens, b.cache_write_tokens};
    std::map<std::string, std::string> blocks;
    if (side.name == "K") {
      if (const auto schema = project::load_schema(s.copy)) {
        for (const auto& f : analysis::collect_code_files(*schema)) blocks[f.path] = f.block;
      }
    }
    const auto c = conduct_of(x->output, side, s.copy, [&](const std::string& path) {
      const auto it = blocks.find(path);
      return it == blocks.end() ? std::string() : it->second;
    });
    r.tools = c.tools;
    r.dispatched = c.dispatched;
    r.seen = c.seen;
    r.outside = c.outside;
    std::vector<std::string> foreign;
    std::ranges::set_intersection(c.programs, foreign_programs(plan_, side), std::back_inserter(foreign));
    if (x->timed_out) r.notes.push_back(fmt::format("stopped after {} minutes", plan_.run_minutes));
    if (!c.error.empty()) r.invalid = "the service: " + c.error;
    else if (!c.finished && !x->timed_out) r.invalid = "the service: the session ended without a result: " + base::truncate_utf8(base::trim(x->output), 300);
    else if (!c.forbidden.empty()) r.invalid = "the orchestrator read code: " + base::join(c.forbidden, ", ");
    else if (!foreign.empty()) r.invalid = "it started what belongs to another side: " + base::join(foreign, ", ");
    return {};
  }

  fs::path dir_;
  TrialPlan plan_;
  const TrialOptions& o_;
  const project::Config& cfg_;
  std::map<std::string, std::string> formulas_;
};

struct Loaded {
  TrialPlan plan;
  std::vector<TrialTask> tasks;
  Todo todo;
};
Result<Loaded> load(const fs::path& dir, const TrialOptions& o) {
  auto plan = load_plan(dir);
  if (!plan) return std::unexpected(plan.error());
  if (const auto wrong = wrong_with(*plan); !wrong.empty()) return fail("trial", "trial.json: " + base::join(wrong, "; "));
  auto tasks = load_tasks(dir);
  if (!tasks) return std::unexpected(tasks.error());
  Loaded out{std::move(*plan), std::move(*tasks), {}};
  auto t = todo(dir, out.plan, out.tasks, o);
  if (!t) return std::unexpected(t.error());
  out.todo = std::move(*t);
  return out;
}

}  // namespace

std::int64_t TrialRun::all_tokens() const {
  std::int64_t n = 0;
  for (const auto& [_, t] : tokens) n += t.input + t.output + t.cache_read + t.cache_write;
  return n;
}
std::string TrialRun::name() const { return fmt::format("{}-{}-{}", task, side, rep); }

Result<std::vector<TrialRun>> load_runs(const fs::path& dir, bool rehearsal, bool invalid) {
  std::vector<TrialRun> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(folder(dir, rehearsal), ec)) {
    if (e.path().extension() != ".json") continue;
    const auto r = run_of(base::read_file(e.path()).value_or(""));
    if (!r) return fail("trial", e.path().string() + " is no run of a trial");
    if (r->invalid.empty() || invalid) out.push_back(*r);
  }
  std::ranges::sort(out, {}, [](const TrialRun& r) { return std::tuple(r.task, r.side, r.rep); });
  return out;
}

Result<TrialBill> bill_of(const fs::path& dir, const TrialOptions& o) {
  const auto l = load(dir, o);
  if (!l) return std::unexpected(l.error());
  std::map<std::string, std::vector<double>> usd, tokens;
  for (const bool rehearsal : {true, false}) {
    const auto runs = load_runs(dir, rehearsal);
    if (!runs) return std::unexpected(runs.error());
    for (const auto& r : *runs) {
      usd[r.side].push_back(r.usd);
      tokens[r.side].push_back(static_cast<double>(r.all_tokens()));
    }
  }
  TrialBill b;
  b.runs = static_cast<int>(l->todo.cells.size());
  b.done = l->todo.done;
  b.most_usd = b.runs * l->plan.run_usd;
  for (const auto& c : l->todo.cells) {
    const auto& name = c.side->name;
    if (usd.contains(name)) {
      b.likely_usd += median(usd[name]);
      b.likely_tokens += median(tokens[name]);
    } else {
      ++b.unmeasured;
      b.likely_tokens += static_cast<double>(l->plan.run_tokens);
    }
  }
  return b;
}

std::string to_text(const TrialBill& b) {
  auto out = fmt::format("{} runs to do, {} done already\nat most ${:.2f}: every run stops at its limit\n", b.runs, b.done, b.most_usd);
  if (b.runs == 0) return out;
  if (b.unmeasured == 0) {
    out += fmt::format("likely about ${:.2f} and {:.1f}M tokens, by the medians of the runs there are\n", b.likely_usd, b.likely_tokens / 1e6);
  } else {
    out += fmt::format("about {:.1f}M tokens; {} runs are of sides nobody has seen run yet, only a rehearsal says what they cost\n", b.likely_tokens / 1e6, b.unmeasured);
  }
  return out;
}

Result<TrialOutcome> run_trial(const fs::path& dir, const TrialOptions& o, const project::Config& cfg) {
  if (auto r = expect_frozen(dir, "formulas"); !r) return std::unexpected(r.error());
  auto l = load(dir, o);
  if (!l) return std::unexpected(l.error());
  auto f = formulas(dir);
  if (!f) return std::unexpected(f.error());
  const auto say = [&](const std::string& text) {
    if (o.say) o.say(text);
  };
  Stand stand(dir, l->plan, o, cfg, std::move(*f));
  TrialOutcome out;
  out.left = static_cast<int>(l->todo.cells.size());
  for (const auto& c : l->todo.cells) {
    if (out.usd + l->plan.run_usd > o.allowed_usd + 1e-9) {
      out.stopped = fmt::format("${:.2f} of the allowed ${:.2f} are spent, another run may cost ${:.2f}", out.usd, o.allowed_usd, l->plan.run_usd);
      break;
    }
    if (base::cancel_requested()) {
      out.stopped = "stopped by the user";
      break;
    }
    auto r = stand.run(c);
    if (!r) return std::unexpected(r.error());
    if (auto w = stand.write(*r); !w) return std::unexpected(w.error());
    out.usd += r->usd;
    say(fmt::format("{}: {}, ${:.2f}, {:.0f}K tokens, {:.0f} s", r->name(), !r->invalid.empty() ? "does not count (" + r->invalid + ")" : r->passed ? "solved" : "not solved", r->usd,
                    static_cast<double>(r->all_tokens()) / 1000, r->seconds));
    const bool service = r->invalid.starts_with("the service");
    out.left -= r->invalid.empty() ? 1 : 0;
    out.runs.push_back(std::move(*r));
    if (service) {
      out.stopped = out.runs.back().invalid;
      break;
    }
  }
  return out;
}

}  // namespace kk::agents
