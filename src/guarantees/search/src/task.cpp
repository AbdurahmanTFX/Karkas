#include "kk/guarantees/task.hpp"

#include <fmt/format.h>
#include <algorithm>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

using json = nlohmann::json;
using project::Claim;

namespace {

bool known_kind(std::string_view k) { return k == "add" || k == "change" || k == "repair"; }

std::vector<std::string> strings(const json& j, const char* key) {
  std::vector<std::string> out;
  const auto it = j.find(key);
  if (it == j.end() || !it->is_array()) return out;
  for (const auto& x : *it) {
    if (x.is_string()) out.push_back(x.get<std::string>());
  }
  return out;
}

Result<Claim> claim_of(const json& j, const char* where) {
  if (j.is_string()) return project::parse_claim(j.get<std::string>());
  if (!j.is_object()) return fail("spec.task", fmt::format("{}: a claim is a line or {{\"claim\": ..., \"when\": [...]}}", where));
  const auto it = j.contains("claim") ? j.find("claim") : j.find("atom");  // the first experiment said "atom"
  if (it == j.end() || !it->is_string()) return fail("spec.task", fmt::format("{}: an entry without \"claim\"", where));
  auto c = project::parse_claim(it->get<std::string>());
  if (!c) return c;
  for (auto& w : strings(j, "when")) c->when.push_back(std::move(w));
  std::ranges::sort(c->when);
  c->when.erase(std::unique(c->when.begin(), c->when.end()), c->when.end());
  return c;
}

VoidResult claims(const json& j, const char* key, std::vector<Claim>& out) {
  const auto it = j.find(key);
  if (it == j.end() || it->is_null()) return {};
  if (!it->is_array()) return fail("spec.task", fmt::format("\"{}\" is a list", key));
  for (const auto& x : *it) {
    auto c = claim_of(x, key);
    if (!c) return std::unexpected(c.error());
    if (std::ranges::find(out, *c) == out.end()) out.push_back(std::move(*c));
  }
  return {};
}

json claim_json(const Claim& c) {
  auto bare = c;
  bare.when.clear();
  json out{{"claim", bare.str()}};
  if (!c.when.empty()) out["when"] = c.when;
  return out;
}

}  // namespace

Result<Task> task_from_json(const json& j) {
  if (!j.is_object()) return fail("spec.task", "the formula of a task is a JSON object");
  Task t;
  t.id = j.contains("task") && j["task"].is_string() ? j["task"].get<std::string>() : "";
  t.kind = j.contains("kind") && j["kind"].is_string() ? j["kind"].get<std::string>() : "add";
  if (!known_kind(t.kind)) return fail("spec.task", fmt::format("kind '{}' is none of add, change, repair", t.kind));
  if (auto r = claims(j, "need", t.need); !r) return std::unexpected(r.error());
  if (auto r = claims(j, "given", t.given); !r) return std::unexpected(r.error());
  t.context = strings(j, "context");
  t.exclude = strings(j, "exclude_area");
  if (const auto it = j.find("preserve"); it != j.end() && it->is_object()) t.preserve = strings(*it, "defines");
  if (t.preserve.empty()) t.preserve = t.exclude;
  if (const auto it = j.find("symptom"); it != j.end() && it->is_array()) {
    for (const auto& x : *it) {
      auto c = claim_of(x, "symptom");
      if (!c) return std::unexpected(c.error());
      t.symptom.push_back({std::move(*c), base::json_text(x, "observed")});
    }
  }
  t.confidence = j.contains("confidence") && j["confidence"].is_string() ? j["confidence"].get<std::string>() : "";
  t.proposed = strings(j, "proposed_concepts");
  t.notes = j.contains("notes") && j["notes"].is_string() ? j["notes"].get<std::string>() : "";
  return t;
}

json task_to_json(const Task& t) {
  auto list = [](const std::vector<Claim>& of) {
    json out = json::array();
    for (const auto& c : of) out.push_back(claim_json(c));
    return out;
  };
  json j{{"schema", "karkas.spec.task/1.1"}, {"kind", t.kind}, {"need", list(t.need)}, {"given", json::array()}, {"context", t.context}, {"preserve", {{"defines", t.preserve}}}};
  if (!t.id.empty()) j["task"] = t.id;
  for (const auto& c : t.given) j["given"].push_back(c.str());
  if (!t.exclude.empty()) j["exclude_area"] = t.exclude;
  if (!t.symptom.empty()) {
    j["symptom"] = json::array();
    for (const auto& s : t.symptom) {
      auto x = claim_json(s.claim);
      x["observed"] = s.observed;
      j["symptom"].push_back(std::move(x));
    }
  }
  if (!t.confidence.empty()) j["confidence"] = t.confidence;
  if (!t.proposed.empty()) j["proposed_concepts"] = t.proposed;
  if (!t.notes.empty()) j["notes"] = t.notes;
  return j;
}

Result<Task> parse_task(std::string_view line) {
  Task t;
  line = base::trim(line);
  for (std::string_view k : {"add", "change", "repair"}) {
    if (line.starts_with(k) && base::trim(line.substr(k.size())).starts_with(":")) {
      t.kind = k;
      line = line.substr(line.find(':') + 1);
      break;
    }
  }
  auto claims_in = [](std::string_view text, std::vector<Claim>& out) -> VoidResult {
    for (const auto& one : base::split(text, ';')) {
      auto c = project::parse_claim(one);
      if (!c) return std::unexpected(c.error());
      if (std::ranges::find(out, *c) == out.end()) out.push_back(std::move(*c));
    }
    return {};
  };
  const auto pieces = base::split(line, '|');
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    const std::string_view piece = pieces[i];
    const auto colon = piece.find(':');
    const auto key = i == 0 ? std::string_view() : base::trim(piece.substr(0, colon));
    const auto rest = i == 0 ? piece : base::trim(piece.substr(colon == std::string_view::npos ? piece.size() : colon + 1));
    std::vector<Claim> shows;
    if (key == "when") t.context = base::split(rest, '&');
    else if (key == "preserve") t.preserve = base::split(rest, ',');
    else if (i > 0 && key != "given" && key != "symptom") return fail("spec.task", fmt::format("'{}' is none of given, when, preserve, symptom", key));
    else if (auto r = claims_in(rest, i == 0 ? t.need : key == "given" ? t.given : shows); !r) return std::unexpected(r.error());
    for (auto& c : shows) t.symptom.push_back({std::move(c), ""});
  }
  if (t.need.empty()) return fail("spec.task", "a task needs a claim: \"decodes(block) @multithread; reports(error_message, user)\"");
  return t;
}

std::string task_line(const Task& t) {
  auto list = [](const auto& of, auto claim) {
    std::vector<std::string> out;
    for (const auto& x : of) out.push_back(claim(x).str());
    return base::join(out, "; ");
  };
  auto same = [](const Claim& c) -> const Claim& { return c; };
  std::string out = t.kind + ": " + list(t.need, same);
  if (!t.given.empty()) out += " | given: " + list(t.given, same);
  if (!t.context.empty()) out += " | when: " + base::join(t.context, " & ");
  if (!t.preserve.empty()) out += " | preserve: " + base::join(t.preserve, ", ");
  if (!t.symptom.empty()) out += " | symptom: " + list(t.symptom, [](const Symptom& s) -> const Claim& { return s.claim; });
  return out;
}

std::vector<std::string> check_task(const project::Words& words, const Task& t) {
  // The checks of a card, on a card made of the claims of the task.
  project::Block b;
  b.id = "task";
  project::PartDecl part;
  part.name = "task";
  b.parts.push_back(part);
  int n = 0;
  auto add = [&](const Claim& c) {
    project::Need need;
    need.part = "task";
    need.id = ++n;
    need.claim = c;
    b.needs.push_back(std::move(need));
  };
  for (const auto& c : t.need) add(c);
  for (const auto& c : t.given) add(c);
  for (const auto& s : t.symptom) add(s.claim);
  std::vector<std::string> out;
  std::set<std::string> said;
  for (const auto& i : project::check_formula(words, b)) {
    if (i.severity == 'E' && said.insert(i.message).second) out.push_back(i.message);
  }
  for (const auto& c : t.context) {
    const auto* w = words.find(c);
    const auto near = w == nullptr ? words.nearest(c) : std::string();
    if (w == nullptr) out.push_back(fmt::format("context: no word '{}' in the dictionary{}", c, near.empty() ? "" : fmt::format(" (did you mean '{}'?)", near)));
    else if (!w->condition) out.push_back(fmt::format("context: '{}' is a type, a situation is a cond", c));
  }
  for (const auto& a : t.preserve) {
    if (!words.has_area(a)) out.push_back(fmt::format("preserve: no area '{}' in the dictionary", a));
  }
  if (t.need.empty()) out.emplace_back("need is empty: nothing to look for");
  return out;
}

}  // namespace kk::guarantees
