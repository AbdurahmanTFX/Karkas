#include "kk/agents/trial_plan.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr const char* kPlan = "karkas.trial/1";
constexpr const char* kTasks = "karkas.trial.tasks/1";
const std::set<std::string> kSides = {"A", "B", "G", "K", "K1"};

// Both ways over the same list: a field that is written is read.
template <class Json, class Visit>
void plan_fields(Json& j, Visit&& v, TrialPlan& p) {
  v(j, "name", p.name);
  v(j, "repository", p.repository);
  v(j, "base", p.base);
  v(j, "last", p.last);
  v(j, "model", p.model);
  v(j, "auth", p.auth);
  v(j, "reps", p.reps);
  v(j, "seed", p.seed);
  v(j, "tasks_least", p.tasks_least);
  v(j, "tasks_most", p.tasks_most);
  v(j, "area_share", p.area_share);
  v(j, "check", p.check);
  v(j, "check_minutes", p.check_minutes);
  v(j, "run_minutes", p.run_minutes);
  v(j, "run_usd", p.run_usd);
  v(j, "run_tokens", p.run_tokens);
  v(j, "profiles", p.profiles);
}
template <class Json, class Visit>
void side_fields(Json& j, Visit&& v, TrialSide& s) {
  v(j, "name", s.name);
  v(j, "model", s.model);
  v(j, "worker", s.worker);
  v(j, "mcp", s.mcp);
  v(j, "prepare", s.prepare);
}
template <class Json, class Visit>
void gate_fields(Json& j, Visit&& v, TrialGate& g) {
  v(j, "hit_any", g.hit_any);
  v(j, "hit_3", g.hit_3);
  v(j, "alone", g.alone);
  v(j, "recall_add", g.recall_add);
  v(j, "cause", g.cause);
  v(j, "found", g.found);
  v(j, "seen", g.seen);
  v(j, "worse", g.worse);
  v(j, "cost", g.cost);
  v(j, "time", g.time);
  v(j, "pays_after", g.pays_after);
}
template <class Json, class Visit>
void task_fields(Json& j, Visit&& v, TrialTask& t) {
  v(j, "id", t.id);
  v(j, "commit", t.commit);
  v(j, "title", t.title);
  v(j, "kind", t.kind);
  v(j, "text", t.text);
  v(j, "human_text", t.human_text);
  v(j, "truth", t.truth);
  v(j, "functions", t.functions);
  v(j, "outside", t.outside);
  v(j, "area", t.area);
  v(j, "tells", t.tells);
  v(j, "tests", t.tests);
  v(j, "check", t.check);
  v(j, "only_search", t.only_search);
  v(j, "known", t.known);
}

struct Write {
  template <class T>
  void operator()(json& j, const char* key, const T& value) const { j[key] = value; }
};
struct Read {
  template <class T>
  void operator()(const json& j, const char* key, T& value) const {
    if (const auto it = j.find(key); it != j.end()) value = it->get<T>();
  }
};

Result<json> read(const fs::path& file, std::string_view schema) {
  auto text = base::read_file(file);
  if (!text) return std::unexpected(text.error());
  auto j = json::parse(*text, nullptr, false);
  if (!j.is_object() || base::json_str(j, "schema") != schema) return fail("trial", fmt::format("{} is no {}", file.string(), schema));
  return j;
}

}  // namespace

const TrialSide* TrialPlan::side(const std::string& of) const {
  const auto it = std::ranges::find(sides, of, &TrialSide::name);
  return it == sides.end() ? nullptr : &*it;
}

Result<TrialPlan> load_plan(const fs::path& dir) {
  const auto j = read(dir / "trial.json", kPlan);
  if (!j) return std::unexpected(j.error());
  try {
    TrialPlan p;
    plan_fields(*j, Read{}, p);
    for (const auto& s : j->value("sides", json::array())) side_fields(s, Read{}, p.sides.emplace_back());
    if (j->contains("gate")) gate_fields((*j)["gate"], Read{}, p.gate);
    return p;
  } catch (const json::exception& e) {
    return fail("trial", fmt::format("{}: {}", (dir / "trial.json").string(), e.what()));
  }
}

VoidResult save_plan(const fs::path& dir, const TrialPlan& plan) {
  auto p = plan;
  json j = {{"schema", kPlan}, {"sides", json::array()}, {"gate", json::object()}};
  plan_fields(j, Write{}, p);
  for (auto& s : p.sides) side_fields(j["sides"].emplace_back(json::object()), Write{}, s);
  gate_fields(j["gate"], Write{}, p.gate);
  return base::write_file(dir / "trial.json", base::dump_json(j, 2) + "\n");
}

std::vector<std::string> wrong_with(const TrialPlan& p) {
  std::vector<std::string> out;
  auto need = [&](bool ok, std::string what) {
    if (!ok) out.push_back(std::move(what));
  };
  need(!p.repository.empty() && fs::is_directory(p.repository), "repository: the folder of a git repository");
  need(!p.base.empty(), "base: the commit the cards are written for");
  need(!p.last.empty(), "last: the commit up to which tasks are taken");
  need(!p.check.empty(), "check: the command that builds a copy and runs its tests");
  need(p.auth == "api" || p.auth == "subscription", "auth: api | subscription");
  need(p.reps >= 1 && p.reps <= 20, "reps: 1..20");
  need(p.tasks_least >= 1 && p.tasks_least <= p.tasks_most, "tasks_least, tasks_most: at least one, the least not above the most");
  need(p.area_share > 0 && p.area_share <= 1, "area_share: above 0 up to 1");
  need(p.run_usd > 0, "run_usd: the most one run may cost");
  need(p.run_minutes > 0 && p.check_minutes > 0, "run_minutes, check_minutes: above 0");
  need(!p.profiles.empty(), "profiles: at least one of the search");
  need(p.side("A") != nullptr, "sides: A is what the others are compared with");
  std::set<std::string> seen;
  for (const auto& s : p.sides) {
    need(kSides.contains(s.name), fmt::format("sides: '{}' is none of A, B, G, K, K1", s.name));
    need(seen.insert(s.name).second, fmt::format("sides: {} stands there twice", s.name));
    need(s.name != "G" || !s.mcp.empty(), "sides: G needs mcp, the settings of its servers");
    need(s.name == "G" || (s.mcp.empty() && s.prepare.empty()), fmt::format("sides: mcp and prepare are for G, not for {}", s.name));
    need(s.name == "K" || s.worker.empty(), fmt::format("sides: worker is for K, not for {}", s.name));
  }
  return out;
}

Result<std::vector<TrialTask>> load_tasks(const fs::path& dir) {
  const auto j = read(dir / "tasks.json", kTasks);
  if (!j) return std::unexpected(j.error());
  try {
    std::vector<TrialTask> out;
    std::set<std::string> ids;
    for (const auto& t : j->value("tasks", json::array())) {
      auto& x = out.emplace_back();
      task_fields(t, Read{}, x);
      if (x.id.empty() || base::to_ident(x.id) != x.id || !ids.insert(x.id).second) return fail("trial", fmt::format("tasks.json: '{}' is no name of a task, or stands there twice", x.id));
      if (x.kind != "add" && x.kind != "change" && x.kind != "repair") return fail("trial", fmt::format("tasks.json: {} is add, change or repair, not '{}'", x.id, x.kind));
    }
    return out;
  } catch (const json::exception& e) {
    return fail("trial", fmt::format("{}: {}", (dir / "tasks.json").string(), e.what()));
  }
}

VoidResult save_tasks(const fs::path& dir, const std::vector<TrialTask>& tasks) {
  json j = {{"schema", kTasks}, {"tasks", json::array()}};
  for (auto t : tasks) task_fields(j["tasks"].emplace_back(json::object()), Write{}, t);
  return base::write_file(dir / "tasks.json", base::dump_json(j, 2) + "\n");
}

}  // namespace kk::agents
