#include "kk/agents/trial_report.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/trial_figures.hpp"
#include "kk/agents/trial_freeze.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/agents/trial_runs.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/measure.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

struct Spent {
  double usd = 0, tokens = 0;
};

// What the search gave for one task.
struct Place {
  std::string problem, kind;
  std::size_t low = 0, high = 0, found = 0;
  bool alone = false;
  double recall = 0;
  int lines = 0, tokens = 0;
};
struct Profile {
  std::string name;
  std::map<std::string, Place> of;  // by task
};

// The runs of a task by one side, as one number each.
struct OfTask {
  int runs = 0;
  double solved = 0, usd = 0, tokens = 0, seconds = 0, turns = 0;
};

struct Versus {
  int tasks = 0;
  TrialInterval tokens, usd, time, solved;  // ratios; a difference of shares
  double chance = 1;                        // of the tokens, by signed ranks
  double sum = 0, sum_a = 0;                // tokens over the tasks both did
};

json read(const fs::path& file) { return json::parse(base::read_file(file).value_or(""), nullptr, false); }

std::string pct(double x) { return fmt::format("{:.0f} %", x * 100); }
std::string cell(std::string s, std::size_t most = 90) { return base::replace_all(base::replace_all(base::truncate_utf8(std::move(s), most), "\n", " "), "|", "\\|"); }

class Report {
 public:
  static Result<Report> read_all(const fs::path& dir) {
    Report r;
    r.dir_ = dir;
    auto plan = load_plan(dir);
    if (!plan) return std::unexpected(plan.error());
    r.plan_ = std::move(*plan);
    auto tasks = load_tasks(dir);
    if (!tasks) return std::unexpected(tasks.error());
    r.tasks_ = std::move(*tasks);
    auto runs = load_runs(dir, false, true);
    if (!runs) return std::unexpected(runs.error());
    r.runs_ = std::move(*runs);
    r.take_search(read(dir / "navigation.json"));
    r.take_costs();
    r.take_runs();
    return r;
  }

  TrialReport make() {
    TrialReport out;
    judge(out.gate);
    out.text = head(out.gate) + what() + search() + misses() + sides() + marking() + groups() + limits() + again();
    return out;
  }

 private:
  void take_search(const json& j) {
    if (!j.is_object()) return;
    for (const auto& p : j.value("profiles", json::array())) {
      auto& x = profiles_.emplace_back(Profile{base::json_text(p, "profile"), {}});
      for (const auto& a : p.value("answers", json::array())) {
        Place y;
        y.problem = base::json_text(a, "problem");
        y.kind = base::json_text(a, "kind");
        y.low = a.value("low", std::size_t{0});
        y.high = a.value("high", std::size_t{0});
        y.found = a.value("found", std::size_t{0});
        y.alone = a.value("alone", false);
        y.recall = a.value("recall", 0.0);
        y.lines = a.value("lines", 0);
        y.tokens = a.value("tokens", 0);
        x.of[base::json_text(a, "id")] = std::move(y);
      }
    }
  }

  void take_costs() {
    if (const auto j = read(dir_ / "cards" / "cost.json"); j.is_object()) {
      cards_ = {j.value("usd", 0.0), j.value("input", 0.0) + j.value("output", 0.0) + j.value("cache_read", 0.0) + j.value("cache_write", 0.0)};
    }
    if (const auto j = read(dir_ / "formulas.json"); j.is_object()) said_ = {j.value("usd", 0.0), j.value("tokens", 0.0)};
    if (const auto j = read(dir_ / "causes.json"); j.is_object()) {
      for (const auto& c : j.value("causes", json::array())) {
        auto& parts = causes_[base::json_text(c, "id")];
        for (const auto& p : c.value("parts", json::array())) parts.push_back(p.get<std::string>());
      }
      read_ = {j.value("usd", 0.0), j.value("tokens", 0.0)};
    }
  }

  // The translator works for K and K1: its share belongs to their runs.
  void take_runs() {
    const double each = tasks_.empty() ? 0 : 1.0 / static_cast<double>(tasks_.size());
    std::map<std::string, std::map<std::string, std::vector<const TrialRun*>>> of;
    for (const auto& r : runs_) {
      if (r.invalid.empty()) of[r.side][r.task].push_back(&r);
      else invalid_[r.side].push_back(&r);
    }
    for (const auto& [side, tasks] : of) {
      const bool searches = side == "K" || side == "K1";
      for (const auto& [task, runs] : tasks) {
        std::vector<double> usd, tokens, seconds, turns;
        auto& x = sides_[side][task];
        for (const auto* r : runs) {
          x.solved += r->passed ? 1 : 0;
          usd.push_back(r->usd);
          tokens.push_back(static_cast<double>(r->all_tokens()));
          seconds.push_back(r->seconds);
          turns.push_back(r->turns);
        }
        x.runs = static_cast<int>(runs.size());
        x.solved /= x.runs;
        x.usd = median(usd) + (searches ? said_.usd * each : 0);
        x.tokens = median(tokens) + (searches ? said_.tokens * each : 0);
        x.seconds = median(seconds);
        x.turns = median(turns);
      }
    }
  }

  [[nodiscard]] std::optional<Versus> against(const std::string& side, const std::string& other) const {
    const auto a = sides_.find(side), b = sides_.find(other);
    if (a == sides_.end() || b == sides_.end()) return std::nullopt;
    Versus v;
    std::vector<double> tokens, usd, time, solved, logs;
    for (const auto& [task, x] : a->second) {
      const auto it = b->second.find(task);
      if (it == b->second.end()) continue;
      const auto& y = it->second;
      ++v.tasks;
      solved.push_back(x.solved - y.solved);
      if (y.tokens > 0) tokens.push_back(x.tokens / y.tokens);
      if (y.usd > 0) usd.push_back(x.usd / y.usd);
      if (y.seconds > 0) time.push_back(x.seconds / y.seconds);
      if (x.tokens > 0 && y.tokens > 0) logs.push_back(std::log(x.tokens / y.tokens));
      v.sum += x.tokens;
      v.sum_a += y.tokens;
    }
    if (v.tasks == 0) return std::nullopt;
    v.tokens = ratio_interval(tokens, 0.95, plan_.seed);
    v.usd = ratio_interval(usd, 0.95, plan_.seed);
    v.time = ratio_interval(time, 0.95, plan_.seed);
    v.solved = mean_interval(solved, 0.90, plan_.seed);
    v.chance = signed_ranks(logs);
    return v;
  }

  [[nodiscard]] double whole_marking() const { return cards_.tokens + read_.tokens; }  // saying the tasks is in the runs already
  // Tasks until the cards are paid; none: K takes no less than A.
  [[nodiscard]] std::optional<double> pays_after(const Versus& v) const {
    const auto saved = (v.sum_a - v.sum) / v.tasks;
    if (saved <= 0) return std::nullopt;
    return whole_marking() / saved;
  }

  [[nodiscard]] guarantees::Share share(const Profile& p, const std::function<bool(const Place&)>& hit, const std::function<bool(const TrialTask&)>& of = {}) const {
    int n = 0, hits = 0;
    for (const auto& t : tasks_) {
      const auto it = p.of.find(t.id);
      if (it == p.of.end() || (of && !of(t))) continue;
      ++n;
      hits += hit(it->second) ? 1 : 0;
    }
    return guarantees::wilson(hits, n);
  }
  static bool any(const Place& p) { return p.low > 0; }
  static bool three(const Place& p) { return p.high > 0 && p.high <= 3; }
  static bool alone(const Place& p) { return p.alone; }

  [[nodiscard]] std::optional<double> recall_of(const Profile& p, const std::string& kind) const {
    double sum = 0;
    int n = 0;
    for (const auto& t : tasks_) {
      const auto it = p.of.find(t.id);
      if (t.kind != kind || it == p.of.end()) continue;
      sum += it->second.recall;
      ++n;
    }
    return n == 0 ? std::nullopt : std::optional(sum / n);
  }

  // The first place a model named for a bug lies in a block that had to change.
  [[nodiscard]] std::optional<guarantees::Share> caused() const {
    int n = 0, right = 0;
    for (const auto& t : tasks_) {
      const auto it = causes_.find(t.id);
      if (it == causes_.end()) continue;
      ++n;
      if (it->second.empty()) continue;
      const auto block = it->second.front().substr(0, it->second.front().find(':'));
      right += std::ranges::find(t.truth, block) != t.truth.end() ? 1 : 0;
    }
    return n == 0 ? std::nullopt : std::optional(guarantees::wilson(right, n));
  }

  [[nodiscard]] std::optional<double> seen() const {
    std::vector<double> v;
    for (const auto& r : runs_) {
      if (r.side == "K" && r.invalid.empty()) v.push_back(r.seen);
    }
    return v.empty() ? std::nullopt : std::optional(median(v));
  }

  void judge(std::vector<TrialVerdict>& gate) const {
    const auto& g = plan_.gate;
    auto add = [&](std::string what, std::string wanted, std::optional<std::string> got, bool holds) {
      gate.push_back({std::move(what), std::move(wanted), got ? *got : "not measured", got ? std::optional(holds) : std::nullopt});
    };
    const auto* p = profiles_.empty() || profiles_.front().of.empty() ? nullptr : &profiles_.front();
    auto of_share = [&](const char* what, double least, bool (*hit)(const Place&)) {
      if (p == nullptr) return add(what, "at least " + pct(least), std::nullopt, false);
      const auto s = share(*p, hit);
      add(what, "at least " + pct(least), fmt::format("{} ({} of {}, {} to {})", pct(s.value()), s.hit, s.of, pct(s.low), pct(s.high)), s.value() >= least - 1e-9);
    };
    of_share("found at all", g.hit_any, any);
    of_share("among the first three", g.hit_3, three);
    of_share("first, alone", g.alone, alone);
    std::vector<double> sizes;
    if (p != nullptr) {
      for (const auto& [_, x] : p->of) sizes.push_back(static_cast<double>(x.found));
    }
    add("blocks in an answer, median", fmt::format("at most {:g}", g.found), p == nullptr ? std::nullopt : std::optional(fmt::format("{:g}", median(sizes))), median(sizes) <= g.found);
    const auto recall = p == nullptr ? std::nullopt : recall_of(*p, "add");
    add("recall, tasks that add", "at least " + pct(g.recall_add), recall ? std::optional(pct(*recall)) : std::nullopt, recall.value_or(0) >= g.recall_add - 1e-9);
    const auto cause = caused();
    add("the cause of a bug first, after reading", "at least " + pct(g.cause), cause ? std::optional(fmt::format("{} ({} of {})", pct(cause->value()), cause->hit, cause->of)) : std::nullopt,
        cause && cause->value() >= g.cause - 1e-9);
    const auto read = seen();
    add("tokens read to know where, median", fmt::format("at most {:g}", g.seen), read ? std::optional(fmt::format("{:.0f}", *read)) : std::nullopt, read.value_or(0) <= g.seen);
    const auto v = against("K", "A");
    add("solved, K less A", fmt::format("the interval above -{:.0f} points", g.worse * 100),
        v ? std::optional(fmt::format("{:+.0f} points ({:+.0f} to {:+.0f})", v->solved.value * 100, v->solved.low * 100, v->solved.high * 100)) : std::nullopt, v && v->solved.low > -g.worse);
    const auto full = v && v->sum_a > 0 ? std::optional((v->sum + whole_marking()) / v->sum_a) : std::nullopt;
    add("tokens, K with the marking to A", fmt::format("at most {:g}", g.cost), full ? std::optional(fmt::format("{:.2f} (without it {:.2f})", *full, v->sum / v->sum_a)) : std::nullopt,
        full.value_or(9e9) <= g.cost);
    const auto pays = v ? pays_after(*v) : std::nullopt;
    add("the marking is paid after", fmt::format("at most {:g} tasks", g.pays_after), v ? std::optional(pays ? fmt::format("{:.0f} tasks", *pays) : std::string("never: K takes no less than A")) : std::nullopt,
        pays && *pays <= g.pays_after);
    add("time, K to A", fmt::format("at most {:g}", g.time), v ? std::optional(fmt::format("{:.2f}", v->time.value)) : std::nullopt, v && v->time.value <= g.time);
  }

  [[nodiscard]] std::string head(const std::vector<TrialVerdict>& gate) const {
    const auto reached = std::ranges::count_if(gate, [](const auto& v) { return v.holds == true; });
    const auto missed = std::ranges::count_if(gate, [](const auto& v) { return v.holds == false; });
    const auto open = static_cast<std::ptrdiff_t>(gate.size()) - reached - missed;
    std::string out = fmt::format("# {}: what came out\n\n", plan_.name);
    out += fmt::format("{} of {} thresholds reached, {} missed, {} not measured. {}\n\n", reached, gate.size(), missed, open,
                       missed > 0 ? "The gate does not hold as announced; the misses below say where." : open > 0 ? "The gate cannot be judged before the rest is measured." : "The gate holds; a person decides.");
    out += "| measure | threshold | came out | |\n|---|---|---|---|\n";
    for (const auto& v : gate) out += fmt::format("| {} | {} | {} | {} |\n", v.what, v.wanted, v.got, !v.holds ? "?" : *v.holds ? "reached" : "**missed**");
    out += "\n";
    auto versus = [&](const char* id, const std::string& side, const std::string& other) {
      if (const auto v = against(side, other)) {
        out += fmt::format("- {}: {} takes {:.2f} of the tokens of {} ({:.2f} to {:.2f}, p = {:.3f}), {:.2f} of its money, over {} tasks\n", id, side, v->tokens.value, other, v->tokens.low, v->tokens.high,
                           v->chance, v->usd.value, v->tasks);
      }
    };
    versus("H2", "K", "A");
    versus("H5", "K", "B");
    versus("H5", "K", "G");
    versus("H6", "K1", "A");
    versus("H6", "K", "K1");
    if (const auto* legacy = named("legacy"); legacy != nullptr && !profiles_.empty() && legacy != &profiles_.front()) {
      int first = 0, second = 0;
      for (const auto& [id, x] : profiles_.front().of) {
        const auto it = legacy->of.find(id);
        if (it == legacy->of.end()) continue;
        first += three(x) && !three(it->second) ? 1 : 0;
        second += !three(x) && three(it->second) ? 1 : 0;
      }
      out += fmt::format("- H4: among the first three only by {}: {} tasks, only by legacy: {}, p = {:.3f}\n", profiles_.front().name, first, second, guarantees::same_chance(first, second));
    }
    return out;
  }

  [[nodiscard]] const Profile* named(const std::string& name) const {
    const auto it = std::ranges::find(profiles_, name, &Profile::name);
    return it == profiles_.end() ? nullptr : &*it;
  }

  [[nodiscard]] std::string what() const {
    std::string out = fmt::format("\n## What was measured\n\n{}, cards at `{}`, commits up to `{}`. {} tasks, {} of them for the search only. Model {}.\n", plan_.repository, plan_.base, plan_.last,
                                  tasks_.size(), std::ranges::count_if(tasks_, [](const auto& t) { return !t.only_search.empty(); }), plan_.model);
    if (const auto j = read(dir_ / "known.json"); j.is_object()) out += fmt::format("Asked without the code, the model named {} of the functions of some files right.\n", pct(j.value("share", 0.0)));
    const auto d = deviations(dir_);
    out += d.empty() ? "\nNothing was changed after it was announced.\n" : fmt::format("\nChanged after it was announced ({}):\n", d.size());
    for (const auto& x : d) out += "- " + x + "\n";
    return out;
  }

  [[nodiscard]] std::string search() const {
    if (profiles_.empty()) return "\n## The search\n\nnot measured: karkas trial search\n";
    std::string out = "\n## The search\n\n| profile | tasks | found | first three | alone | recall | blocks, median |\n|---|---|---|---|---|---|---|\n";
    for (const auto& p : profiles_) {
      double recall = 0;
      std::vector<double> sizes;
      for (const auto& [_, x] : p.of) {
        recall += x.recall;
        sizes.push_back(static_cast<double>(x.found));
      }
      out += fmt::format("| {} | {} | {} | {} | {} | {} | {:g} |\n", p.name, p.of.size(), pct(share(p, any).value()), pct(share(p, three).value()), pct(share(p, alone).value()),
                         pct(p.of.empty() ? 0 : recall / static_cast<double>(p.of.size())), median(sizes));
    }
    out += "\n| task | kind | what had to change | place | recall | blocks | lines | the cause a model named |\n|---|---|---|---|---|---|---|---|\n";
    for (const auto& t : tasks_) {
      const auto it = profiles_.front().of.find(t.id);
      if (it == profiles_.front().of.end()) continue;
      const auto& x = it->second;
      const auto c = causes_.find(t.id);
      out += fmt::format("| {} {} | {} | {} | {} | {} | {} | {} | {} |\n", t.id, cell(t.title, 60), t.kind, cell(base::join(t.truth, ", ")),
                         x.low == 0 ? "**not found**" : x.low == x.high ? std::to_string(x.low) : fmt::format("{}..{}", x.low, x.high), pct(x.recall), x.found, x.lines,
                         c == causes_.end() || c->second.empty() ? "" : cell(c->second.front()));
    }
    return out;
  }

  [[nodiscard]] std::string misses() const {
    if (profiles_.empty()) return {};
    std::string out;
    for (const auto& t : tasks_) {
      const auto it = profiles_.front().of.find(t.id);
      if (it == profiles_.front().of.end() || three(it->second)) continue;
      const auto& x = it->second;
      const std::string why = !x.problem.empty() ? x.problem
                              : x.low > 0        ? fmt::format("found, but at place {}..{} of {}", x.low, x.high, x.found)
                              : t.truth.empty()  ? "nothing of it lies in a block"
                                                 : "no guarantee of these blocks answers the formula";
      out += fmt::format("- {} ({}): {}. The formula: `{}`\n", t.id, base::join(t.truth, ", "), why, formula_of(t.id));
    }
    return "\n## The misses\n\n" + (out.empty() ? "Every task has its place among the first three.\n" : out + "\nWhether the card, the formula, a rule or the size of a block is to blame has to be read there by a person.\n");
  }

  [[nodiscard]] std::string formula_of(const std::string& id) const {
    const auto j = read(dir_ / "formulas.json");
    if (!j.is_object()) return {};
    for (const auto& q : j.value("questions", json::array())) {
      if (base::json_text(q, "id") == id) return base::json_text(q, "formula");
    }
    return {};
  }

  [[nodiscard]] std::string sides() const {
    if (sides_.empty()) return "\n## Whole runs\n\nnot measured: karkas trial run\n";
    std::string out = "\n## Whole runs\n\n| side | tasks | runs | solved | tokens, median | $ a task | seconds, median | turns, median | runs that do not count |\n|---|---|---|---|---|---|---|---|---|\n";
    for (const auto& s : plan_.sides) {
      const auto it = sides_.find(s.name);
      if (it == sides_.end()) continue;
      std::vector<double> tokens, usd, seconds, turns, solved;
      int runs = 0;
      for (const auto& [_, x] : it->second) {
        runs += x.runs;
        solved.push_back(x.solved);
        tokens.push_back(x.tokens);
        usd.push_back(x.usd);
        seconds.push_back(x.seconds);
        turns.push_back(x.turns);
      }
      const auto bad = invalid_.find(s.name);
      double lost = 0;
      if (bad != invalid_.end()) {
        for (const auto* r : bad->second) lost += r->usd;
      }
      out += fmt::format("| {} | {} | {} | {} | {:.0f}K | {:.3f} | {:.0f} | {:g} | {} |\n", s.name, it->second.size(), runs, pct(mean_interval(solved, 0.9, plan_.seed).value), median(tokens) / 1000,
                         mean_interval(usd, 0.9, plan_.seed).value, median(seconds), median(turns), bad == invalid_.end() ? "0" : fmt::format("{} (${:.2f})", bad->second.size(), lost));
    }
    out += "\n| tokens by kind | input | output | read from the cache | written to it |\n|---|---|---|---|---|\n";
    for (const auto& s : plan_.sides) {
      ModelTokens all;
      std::set<std::string> models;
      for (const auto& r : runs_) {
        if (r.side != s.name || !r.invalid.empty()) continue;
        for (const auto& [model, t] : r.tokens) {
          models.insert(model);
          all.input += t.input;
          all.output += t.output;
          all.cache_read += t.cache_read;
          all.cache_write += t.cache_write;
        }
      }
      const auto sum = static_cast<double>(all.input + all.output + all.cache_read + all.cache_write);
      if (sum <= 0) continue;
      auto part = [&](std::int64_t n) { return fmt::format("{:.1f} %", 100 * static_cast<double>(n) / sum); };
      out += fmt::format("| {} ({}) | {} | {} | {} | {} |\n", s.name, base::join(std::vector<std::string>(models.begin(), models.end()), ", "), part(all.input), part(all.output), part(all.cache_read), part(all.cache_write));
    }
    out += "\n| task |";
    for (const auto& s : plan_.sides) out += fmt::format(" {} |", s.name);
    out += "\n|---|";
    for (std::size_t i = 0; i < plan_.sides.size(); ++i) out += "---|";
    out += "\n";
    for (const auto& t : tasks_) {
      if (!t.only_search.empty()) continue;
      out += fmt::format("| {} {} |", t.id, cell(t.title, 60));
      for (const auto& s : plan_.sides) {
        const auto side = sides_.find(s.name);
        const auto x = side == sides_.end() ? decltype(side->second.end()){} : side->second.find(t.id);
        if (side == sides_.end() || x == side->second.end()) out += " |";
        else out += fmt::format(" {:.0f}/{} {:.0f}K |", x->second.solved * x->second.runs, x->second.runs, x->second.tokens / 1000);
      }
      out += "\n";
    }
    int looked = 0, workers = 0;
    for (const auto& r : runs_) {
      if (r.side != "K" || !r.invalid.empty()) continue;
      looked += static_cast<int>(r.outside.size());
      workers += r.dispatched;
    }
    if (workers > 0) out += fmt::format("\nK sent {} workers; they looked into {} files of blocks that were not theirs.\n", workers, looked);
    return out;
  }

  [[nodiscard]] std::string marking() const {
    std::string out = fmt::format("\n## What the guarantees cost\n\nWriting the cards: ${:.2f}, {:.0f}K tokens. Saying the tasks in their words: ${:.4f}, {:.0f}K tokens (in the runs of K and K1). Reading the "
                                  "first places of the bugs: ${:.4f}, {:.0f}K tokens.\n",
                                  cards_.usd, cards_.tokens / 1000, said_.usd, said_.tokens / 1000, read_.usd, read_.tokens / 1000);
    if (const auto v = against("K", "A")) {
      const auto pays = pays_after(*v);
      out += fmt::format("K saves {:.0f}K tokens a task against A: the cards are paid {}.\n", (v->sum_a - v->sum) / v->tasks / 1000, pays ? fmt::format("after {:.0f} tasks", *pays) : "never");
    }
    return out;
  }

  [[nodiscard]] std::string groups() const {
    if (profiles_.empty()) return {};
    std::string out = "\n## By groups of tasks\n\n| tasks | how many | first three | solved by K | solved by A |\n|---|---|---|---|---|\n";
    auto line = [&](const std::string& name, const std::function<bool(const TrialTask&)>& of) {
      const auto s = share(profiles_.front(), three, of);
      if (s.of == 0) return;
      auto solved = [&](const std::string& side) {
        const auto it = sides_.find(side);
        std::vector<double> v;
        for (const auto& t : tasks_) {
          if (it == sides_.end() || !of(t)) continue;
          if (const auto x = it->second.find(t.id); x != it->second.end()) v.push_back(x->second.solved);
        }
        return v.empty() ? std::string() : pct(mean_interval(v, 0.9, plan_.seed).value);
      };
      out += fmt::format("| {} | {} | {} | {} | {} |\n", name, s.of, pct(s.value()), solved("K"), solved("A"));
    };
    for (const std::string kind : {"add", "change", "repair"}) line(kind, [&](const TrialTask& t) { return t.kind == kind; });
    line("the text names a changed file or function", [](const TrialTask& t) { return !t.tells.empty(); });
    line("the text names none", [](const TrialTask& t) { return t.tells.empty(); });
    line("a person wrote the text", [](const TrialTask& t) { return t.human_text; });
    line("the model knew the answer", [](const TrialTask& t) { return t.known; });
    line("the model did not know it", [](const TrialTask& t) { return !t.known; });
    std::set<std::string> areas;
    for (const auto& t : tasks_) areas.insert(t.area);
    for (const auto& a : areas) line("area " + a, [&](const TrialTask& t) { return t.area == a; });
    return out;
  }

  [[nodiscard]] std::string limits() const {
    std::string out = "\n## What this does not say\n\n";
    if (static_cast<int>(tasks_.size()) < plan_.tasks_least) out += fmt::format("- {} tasks instead of the announced {}: the intervals are wide.\n", tasks_.size(), plan_.tasks_least);
    out += "- One repository, one language, models of one family. The intervals speak of tasks like these.\n";
    const auto count = [&](auto of) { return std::ranges::count_if(tasks_, of); };
    if (const auto n = count([](const auto& t) { return t.human_text; }); n > 0) out += fmt::format("- {} texts were written by a person who had seen the solution.\n", n);
    if (const auto n = count([](const auto& t) { return t.known; }); n > 0) out += fmt::format("- {} tasks the model knew without the code.\n", n);
    if (const auto changed = changed_since(dir_); !changed.empty()) out += "- **Files are not as they were announced:** " + base::join(changed, ", ") + ".\n";
    return out;
  }

  [[nodiscard]] std::string again() const {
    return "\n## Again\n\n`karkas trial check`, `search`, `run --allow-usd N` and `report` in this folder; `sha256sum -c prereg.sha256 cards.sha256 selection.sha256 formulas.sha256` says whether it is what was "
           "announced. Logs, changes and results of every run are in `runs/`. What was tried after the numbers were seen belongs into another file.\n";
  }

  fs::path dir_;
  TrialPlan plan_;
  std::vector<TrialTask> tasks_;
  std::vector<TrialRun> runs_;
  std::vector<Profile> profiles_;
  std::map<std::string, std::vector<std::string>> causes_;
  std::map<std::string, std::map<std::string, OfTask>> sides_;
  std::map<std::string, std::vector<const TrialRun*>> invalid_;
  Spent cards_, said_, read_;
};

}  // namespace

VoidResult search_tasks(const fs::path& dir, const guarantees::Book& base) {
  const auto plan = load_plan(dir);
  if (!plan) return std::unexpected(plan.error());
  const auto j = read(dir / "formulas.json");
  if (j.is_discarded()) return fail("trial", "the tasks are not said in the words of the project yet: karkas trial formulas");
  const auto questions = guarantees::questions_from_json(j);
  if (!questions) return std::unexpected(questions.error());
  std::vector<int> lines;
  for (const auto& p : base.assembly().parts) lines.push_back(p.lines);
  json out = {{"schema", "karkas.trial.navigation/1"}, {"profiles", json::array()}};
  for (const auto& name : plan->profiles) {
    const auto v = guarantees::variant_of(name);
    if (!v) return std::unexpected(v.error());
    out["profiles"].push_back(guarantees::to_json(guarantees::navigate(base.schema().words, base.subjects(), lines, *questions, *v)));
  }
  return base::write_file(dir / "navigation.json", base::dump_json(out, 2) + "\n");
}

Result<TrialReport> report_of(const fs::path& dir) {
  try {
    auto r = Report::read_all(dir);
    if (!r) return std::unexpected(r.error());
    return r->make();
  } catch (const json::exception& e) {
    return fail("trial", std::string("a file of the trial cannot be read: ") + e.what());
  }
}

}  // namespace kk::agents
