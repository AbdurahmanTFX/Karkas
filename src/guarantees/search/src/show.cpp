// The answer of the search as text for an agent and as JSON.
#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/search.hpp"

namespace kk::guarantees {

using json = nlohmann::json;

namespace {

// "decodes(a,b) @c": a claim without the spaces a model pays for.
std::string dense(const project::Claim& c) { return base::replace_all(c.str(), ", ", ","); }

// The rows to show: the first `top`, a tie at the end whole as long as it is not longer than that again.
std::size_t shown(const SearchResult& r, std::size_t top) {
  if (r.rows.size() <= top || top == 0) return r.rows.size();
  const auto last = r.rows[top - 1].last;
  return last <= 2 * top ? last : top;
}

// "lib.compress." when every id shown starts with it.
std::string common_prefix(const std::vector<std::string_view>& ids) {
  if (ids.size() < 2) return {};
  std::string_view p = ids.front();
  for (const auto id : ids) {
    std::size_t n = 0;
    while (n < p.size() && n < id.size() && p[n] == id[n]) ++n;
    p = p.substr(0, n);
  }
  const auto dot = p.substr(0, p.find(':')).rfind('.');
  return dot == std::string_view::npos ? std::string() : std::string(p.substr(0, dot + 1));
}

double rounded(double x) { return std::round(x * 1e4) / 1e4; }

std::string place(const Row& r) { return r.first == r.last ? std::to_string(r.first) : fmt::format("{}-{}", r.first, r.last); }

}  // namespace

std::string to_text(const SearchResult& r, const std::vector<Subject>& subjects, const ShowOptions& o) {
  std::vector<std::string> needs;
  for (const auto& q : r.task.need) needs.push_back(dense(q));
  std::string out = fmt::format("{}{} | need: {}\n", r.task.id.empty() ? "" : r.task.id + " ", r.task.kind, base::join(needs, "; "));
  if (!r.task.context.empty()) out += fmt::format("when: {}\n", base::join(r.task.context, " & "));
  for (const auto& a : r.rules) {
    std::vector<std::string> added;
    for (const auto& c : a.added) added.push_back(dense(c));
    out += fmt::format("+{}: {}\n", a.id, base::join(added, "; "));
  }
  const auto n = shown(r, o.top);
  std::vector<std::string_view> ids;
  for (std::size_t i = 0; i < n; ++i) ids.push_back(subjects[r.rows[i].subject].id);
  const auto prefix = common_prefix(ids);
  if (!prefix.empty()) out += fmt::format("(names below are under {})\n", prefix.substr(0, prefix.size() - 1));
  auto name = [&](std::size_t i) {
    const std::string_view id = subjects[i].id;
    return std::string(id.starts_with(prefix) ? id.substr(prefix.size()) : id);
  };
  std::size_t wide = 0;
  for (std::size_t i = 0; i < n; ++i) wide = std::max(wide, name(r.rows[i].subject).size());
  for (std::size_t i = 0; i < n; ++i) {
    const auto& row = r.rows[i];
    std::vector<std::string> hits;
    for (const auto& h : row.hits) {
      auto text = fmt::format("{}={}", dense(h.need), h.via.id);
      if (h.level != Level::Exact) text += fmt::format(" {} {}", to_string(h.level), dense(h.via.claim));
      if (!h.guard.foreign.empty()) text += fmt::format(" only when {}", base::join(h.guard.foreign, " & "));
      hits.push_back(std::move(text));
    }
    out += fmt::format("{:<5}{:<{}}  {:<8}{:<5.2f}{}{}  {}\n", place(row), name(row.subject), wide, row.level, row.score, row.trust, subjects[row.subject].state == "stale" ? " (behind its code)" : "",
                       base::join(hits, "; "));
  }
  if (n < r.rows.size()) out += fmt::format("... {} more\n", r.rows.size() - n);
  if (r.rows.empty()) out += "nothing gives this\n";
  if (!r.homes.empty()) {
    std::vector<std::string> sets;
    for (const auto& h : r.homes) {
      std::vector<std::string> names;
      for (const auto i : h) names.push_back(name(i));
      sets.push_back("[" + base::join(names, " + ") + "]");
    }
    out += "homes: " + base::join(sets, " ") + "\n";
  }
  for (const auto& q : r.uncovered) out += "nobody gives: " + dense(q) + "\n";
  for (const auto& s : r.closure) out += fmt::format("rests on: {} {} for {} ({})\n", s.subject, s.via, s.to, dense(s.need.claim));
  for (const auto& d : r.dropped) out += fmt::format("left out: {} ({})\n", d.subject, d.reason);
  return out;
}

json to_json(const SearchResult& r, const std::vector<Subject>& subjects, const ShowOptions& o) {
  json j{{"schema", "karkas.spec.search/1"}, {"profile", r.profile}, {"task", r.task.id}, {"kind", r.task.kind}};
  auto claims = [](const std::vector<project::Claim>& of) {
    json out = json::array();
    for (const auto& c : of) out.push_back(c.str());
    return out;
  };
  j["formula"] = {{"need", claims(r.task.need)}, {"context", r.task.context}, {"given", claims(r.task.given)}};
  j["conventions_applied"] = json::array();
  for (const auto& a : r.rules) j["conventions_applied"].push_back({{"id", a.id}, {"added", claims(a.added)}});
  j["dropped"] = json::array();
  for (const auto& d : r.dropped) j["dropped"].push_back({{"block", d.subject}, {"reason", d.reason}});
  j["ranking"] = json::array();
  const auto n = shown(r, o.top);
  for (std::size_t i = 0; i < n; ++i) {
    const auto& row = r.rows[i];
    const auto& s = subjects[row.subject];
    json hits = json::array();
    for (const auto& h : row.hits) {
      hits.push_back({{"need", h.need.str()},
                      {"via", h.via.id + " " + h.via.claim.str()},
                      {"match", to_string(h.level)},
                      {"guard", h.guard.foreign},
                      {"guard_factor", rounded(h.guard.factor)},
                      {"src", h.via.trust},
                      {"conv", !h.rule.empty()}});
    }
    j["ranking"].push_back({{"block", s.id}, {"rank", {row.first, row.last}}, {"score", rounded(row.score)}, {"level", row.level}, {"state", s.state}, {"trust", row.trust}, {"hits", hits},
                            {"provides_given", row.given}});
  }
  j["minimal_homes"] = json::array();
  for (const auto& h : r.homes) {
    json set = json::array();
    for (const auto i : h) set.push_back(subjects[i].id);
    j["minimal_homes"].push_back(std::move(set));
  }
  j["uncovered"] = claims(r.uncovered);
  j["closure"] = json::array();
  for (const auto& s : r.closure) {
    j["closure"].push_back({{"block", s.subject}, {"for", s.to}, {"assume", s.need.id + " " + s.need.claim.str()}, {"via", s.via}, {"level", to_string(s.level)}});
  }
  j["stats"] = {{"cards", r.subjects}, {"live", r.live}, {"rows", r.rows.size()}, {"cut", r.cut}};
  return j;
}

}  // namespace kk::guarantees
