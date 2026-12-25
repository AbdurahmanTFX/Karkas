#include "kk/agents/trial_asked.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/finding_options.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr int kFiles = 10;  // of the repository a model is asked about

std::int64_t all(const models::Tokens& t) { return t.input + t.output + t.cache_read + t.cache_write(); }

// A file with one entry for every task: written after each answer, so that nothing that was paid is lost.
class Answers {
 public:
  Answers(fs::path file, const char* list, json head) : file_(std::move(file)), list_(list), j_(std::move(head)) {
    const auto old = json::parse(base::read_file(file_).value_or(""), nullptr, false);
    if (old.is_object() && old.contains(list) && old[list].is_array()) j_ = old;
    for (const char* key : {"usd", "tokens"}) {
      if (!j_.contains(key) || !j_[key].is_number()) j_[key] = 0;
    }
    if (!j_.contains(list_)) j_[list_] = json::array();
  }
  [[nodiscard]] bool has(const std::string& id) const {
    return std::ranges::any_of(j_[list_], [&](const json& x) { return base::json_text(x, "id") == id && !x.contains("problem"); });
  }
  [[nodiscard]] json& head() { return j_; }
  VoidResult add(json x, double usd, std::int64_t tokens) {
    auto& list = j_[list_];
    const auto id = base::json_text(x, "id");
    for (auto it = list.begin(); it != list.end();) it = base::json_text(*it, "id") == id ? list.erase(it) : it + 1;
    list.push_back(std::move(x));
    std::sort(list.begin(), list.end(), [](const json& a, const json& b) { return base::json_text(a, "id") < base::json_text(b, "id"); });  // NOLINT: no range of json has random access
    return save(usd, tokens);
  }
  VoidResult save(double usd, std::int64_t tokens) {
    j_["usd"] = j_["usd"].get<double>() + usd;
    j_["tokens"] = j_["tokens"].get<std::int64_t>() + tokens;
    return base::write_file(file_, base::dump_json(j_, 2) + "\n");
  }

 private:
  fs::path file_;
  const char* list_;
  json j_;
};

// One question for each task that has no answer yet. `spent`: of the allowed sum already.
template <class Wanted, class Ask>
Result<TrialAsking> ask_each(const fs::path& dir, const Answers& answers, double allowed_usd, Wanted&& wanted, Ask&& ask, double spent = 0) {
  const auto tasks = load_tasks(dir);
  if (!tasks) return std::unexpected(tasks.error());
  TrialAsking out;
  out.usd = spent;
  int left = 0;
  for (const auto& t : *tasks) {
    if (!wanted(t) || answers.has(t.id)) continue;
    if (out.stopped.empty() && base::cancel_requested()) out.stopped = "stopped by the user";
    if (out.stopped.empty() && out.usd >= allowed_usd) out.stopped = fmt::format("${:.4f} of the allowed ${:.2f} are spent", out.usd, allowed_usd);
    if (!out.stopped.empty()) {
      ++left;
      continue;
    }
    if (auto r = ask(t, out); !r) return std::unexpected(r.error());
    ++out.asked;
  }
  if (left > 0) out.stopped += fmt::format(", {} tasks are left", left);
  return out;
}

}  // namespace

Result<TrialAsking> ask_known(const fs::path& dir, const analysis::UnitGraph& code, const AskModel& ask, double allowed_usd) {
  const auto plan = load_plan(dir);
  if (!plan) return std::unexpected(plan.error());
  auto tasks = load_tasks(dir);
  if (!tasks) return std::unexpected(tasks.error());
  Answers answers(dir / "known.json", "tasks", {{"schema", "karkas.trial.known/1"}});
  double usd = 0;
  if (auto& head = answers.head(); !head.contains("files") && allowed_usd > 0) {
    // The seed asks the same questions again after one that failed: what was said to a question stays until all of them are answered.
    bool enough = false;
    const auto k = knows_code(code, plan->name, kFiles, plan->seed, [&](const std::string& prompt) -> Result<TrialAnswer> {
      if (head.contains("said") && head["said"].contains(prompt)) return TrialAnswer{base::json_text(head["said"], prompt.c_str()), 0};
      enough = usd >= allowed_usd || base::cancel_requested();
      if (enough) return fail("trial", "no more questions");
      auto said = ask(prompt);
      if (!said) return said;
      usd += said->usd;
      head["said"][prompt] = said->text;
      if (auto r = answers.save(said->usd, 0); !r) return std::unexpected(r.error());
      return said;
    });
    if (!k && !enough) return std::unexpected(k.error());
    if (k) {
      head["share"] = k->share();
      head["files"] = json::array();
      for (const auto& f : k->files) head["files"].push_back({{"path", f.path}, {"names", f.names}, {"right", f.right}});
      head.erase("said");
      if (auto r = answers.save(0, 0); !r) return std::unexpected(r.error());
    }
  }
  auto out = ask_each(dir, answers, allowed_usd, [](const TrialTask&) { return true; }, [&](const TrialTask& t, TrialAsking& sum) -> VoidResult {
    double cost = 0;
    const auto known = knows_task(t, plan->name, [&](const std::string& prompt) {
      auto said = ask(prompt);
      if (said) cost = said->usd;
      return said;
    });
    if (!known) return std::unexpected(known.error());
    sum.usd += cost;
    std::ranges::find(*tasks, t.id, &TrialTask::id)->known = *known;
    return answers.add({{"id", t.id}, {"known", *known}}, cost, 0);
  }, usd);
  if (!out) return out;
  if (auto r = save_tasks(dir, *tasks); !r) return std::unexpected(r.error());
  return out;
}

Result<TrialAsking> say_tasks(const fs::path& dir, const FindTask& find, double allowed_usd) {
  Answers answers(dir / "formulas.json", "questions", {{"schema", "karkas.spec.questions/1"}});
  return ask_each(dir, answers, allowed_usd, [](const TrialTask&) { return true; }, [&](const TrialTask& t, TrialAsking& out) -> VoidResult {
    json x = {{"id", t.id}, {"text", t.text}, {"truth", t.truth}};
    const auto f = find({.text = t.text, .bug = t.kind == "repair", .mark = false, .localize = false});
    if (!f) {
      if (f.error().code == "cancelled") return std::unexpected(f.error());
      out.failed.push_back(t.id + ": " + f.error().message);
      x["problem"] = f.error().message;
      return answers.add(std::move(x), 0, 0);
    }
    x["formula"] = f->formula;
    out.usd += f->cost;
    return answers.add(std::move(x), f->cost, all(f->tokens));
  });
}

Result<TrialAsking> name_causes(const fs::path& dir, const FindTask& find, double allowed_usd) {
  std::map<std::string, std::string> formula;
  const auto said = json::parse(base::read_file(dir / "formulas.json").value_or(""), nullptr, false);
  if (!said.is_object()) return fail("trial", "the tasks are not said in the words of the project yet: karkas trial formulas");
  for (const auto& q : said.value("questions", json::array())) formula[base::json_text(q, "id")] = base::json_text(q, "formula");
  Answers answers(dir / "causes.json", "causes", {{"schema", "karkas.trial.causes/1"}});
  return ask_each(dir, answers, allowed_usd, [&](const TrialTask& t) { return t.kind == "repair" && !formula[t.id].empty(); }, [&](const TrialTask& t, TrialAsking& out) -> VoidResult {
    const auto f = find({.text = t.text, .bug = true, .formula = formula[t.id], .mark = false, .localize = true});
    if (!f) {
      if (f.error().code == "cancelled") return std::unexpected(f.error());
      out.failed.push_back(t.id + ": " + f.error().message);
      return answers.add({{"id", t.id}, {"problem", f.error().message}}, 0, 0);
    }
    out.usd += f->cost;
    return answers.add({{"id", t.id}, {"parts", f->causes}}, f->cost, all(f->tokens));
  });
}

}  // namespace kk::agents
