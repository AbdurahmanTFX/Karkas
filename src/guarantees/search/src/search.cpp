#include "kk/guarantees/search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "homes.hpp"
#include "kk/guarantees/entail.hpp"
#include "kk/project/claim.hpp"

namespace kk::guarantees {

using project::Claim;
using project::Words;

namespace {

int trust_rank(std::string_view t) { return t == "human" ? 3 : t == "test" ? 2 : t == "requirement" ? 1 : 0; }

// Equal sums of weights are equal, whatever the order they were added in.
std::int64_t whole(double x) { return std::llround(x * 1e6); }

struct Match {
  const Offer* offer = nullptr;
  Level level = Level::Exact;
  Guard guard;
  double value = 0;  // weight times guard
};

struct Search {
  const Words& words;
  const std::vector<Subject>& subjects;
  const Profile& p;

  // The claim of a subject that answers a requirement best.
  [[nodiscard]] std::optional<Match> best(const Subject& s, const Claim& want, const std::vector<std::string>& context) const {
    auto situation = context;
    situation.insert(situation.end(), want.when.begin(), want.when.end());
    std::optional<Match> out;
    std::tuple<std::int64_t, int, bool, int> best_key;
    for (const auto& o : s.gives) {
      const auto level = claim_level(words, o.claim, want, p);
      if (!level) continue;
      auto g = guarantees::guard(words, o.claim.when, situation, p);
      if (!g) continue;
      const double value = p.weight[static_cast<std::size_t>(*level)] * g->factor;
      const std::tuple key(whole(value), g->held, !o.inner, trust_rank(o.trust));
      if (out && key <= best_key) continue;
      best_key = key;
      out = Match{&o, *level, std::move(*g), value};
    }
    return out;
  }

  [[nodiscard]] std::optional<std::string> cut(const Subject& s, const Task& t) const {
    if (p.defines) {
      for (const auto& a : s.defines) {
        if (std::ranges::find(t.preserve, a) != t.preserve.end()) return "preserve.defines: " + a;
      }
      return std::nullopt;
    }
    const auto& first = s.defines.empty() ? s.implements : s.defines;
    if (!first.empty() && std::ranges::find(t.exclude, first.front()) != t.exclude.end()) return "exclude_area: " + first.front();
    return std::nullopt;
  }

  // What the rules of the project expect beside the needs.
  std::vector<std::pair<Claim, std::string>> expected(const Task& t, std::vector<AppliedRule>& applied) const {
    std::vector<std::pair<Claim, std::string>> out;
    if (!p.rules) return out;
    for (const auto& r : words.own().rules) {
      if (!r.on.empty() && std::ranges::find(r.on, t.kind) == r.on.end()) continue;
      const bool fits = std::ranges::any_of(t.need, [&](const Claim& q) {
        const auto l = claim_level(words, r.when, q, p);
        return l == Level::Exact || l == Level::Plugin;
      });
      if (!fits) continue;
      AppliedRule a{r.id, {}};
      for (const auto& e : r.expect) {
        if (std::ranges::find(t.need, e) != t.need.end() || std::ranges::find(t.given, e) != t.given.end()) continue;
        if (std::ranges::any_of(out, [&](const auto& x) { return x.first == e; })) continue;
        out.emplace_back(e, r.id);
        a.added.push_back(e);
      }
      if (!a.added.empty()) applied.push_back(std::move(a));
    }
    return out;
  }
};

bool strong(Level l) { return l == Level::Exact || l == Level::Plugin; }

int level_rank(std::string_view l) {
  static constexpr std::string_view kOrder[] = {"exact", "plugin", "guarded", "partial", "conv"};
  return static_cast<int>(std::ranges::find(kOrder, l) - std::begin(kOrder));
}

// Who supplies what the found subjects rest on, as far as it is about the things of the task.
std::vector<Supply> closure(const Search& s, const SearchResult& r, const std::vector<std::size_t>& live) {
  std::vector<Supply> out;
  std::set<std::string> things;
  for (const auto& q : r.task.need) things.insert(q.args.begin(), q.args.end());
  std::set<std::size_t> found;
  std::vector<std::size_t> order;
  auto add = [&](std::size_t i) {
    if (found.insert(i).second) order.push_back(i);
  };
  for (const auto& row : r.rows) {
    if (row.level == "exact" || row.level == "plugin" || row.level == "guarded") add(row.subject);
  }
  for (const auto& h : r.homes) {
    for (const auto i : h) add(i);
  }
  for (const auto i : order) {
    const auto& who = s.subjects[i];
    for (const auto& a : who.needs) {
      if (std::ranges::none_of(a.claim.args, [&](const std::string& x) { return things.contains(x); })) continue;
      if (std::ranges::any_of(r.task.given, [&](const Claim& g) { return claim_level(s.words, a.claim, g, s.p) == Level::Exact || claim_level(s.words, g, a.claim, s.p) == Level::Exact; })) continue;
      for (const auto k : live) {
        const auto& other = s.subjects[k];
        if (found.contains(k)) continue;
        if (!a.met_by.empty() && std::ranges::find(a.met_by, other.id) == a.met_by.end()) continue;
        const auto m = s.best(other, a.claim, r.task.context);
        if (!m || !strong(m->level)) continue;
        out.push_back({other.id, who.id, a, m->offer->id, m->level});
        break;
      }
    }
  }
  return out;
}

}  // namespace

SearchResult search(const Words& words, const std::vector<Subject>& subjects, const Task& task, const Profile& p) {
  const Search s{words, subjects, p};
  SearchResult r;
  r.profile = p.name;
  r.task = task;
  r.subjects = subjects.size();
  const auto conv = s.expected(task, r.rules);

  std::vector<std::size_t> live;
  for (std::size_t i = 0; i < subjects.size(); ++i) {
    if (auto why = s.cut(subjects[i], task)) r.dropped.push_back({subjects[i].id, std::move(*why)});
    else live.push_back(i);
  }
  std::ranges::sort(live, {}, [&](std::size_t i) -> const std::string& { return subjects[i].id; });
  std::ranges::sort(r.dropped, {}, &Dropped::subject);
  r.live = live.size();

  for (const auto i : live) {
    Row row;
    row.subject = i;
    std::size_t hit = 0, unguarded = 0, exact = 0, needs = 0;
    int trust = 3;
    auto take = [&](const Claim& q, const std::string& rule, double weight) {
      auto m = s.best(subjects[i], q, task.context);
      if (!m) return;
      const double v = m->value + p.bonus * m->guard.held;
      row.score += weight * v;
      trust = std::min(trust, trust_rank(m->offer->trust));
      if (rule.empty()) {
        ++needs;
        if (strong(m->level)) ++hit;
        if (strong(m->level) && m->guard.factor >= 1.0) ++unguarded;
        if (m->level == Level::Exact && m->guard.factor >= 1.0) ++exact;
      }
      row.hits.push_back({q, rule, *m->offer, m->level, std::move(m->guard), weight * v});
    };
    for (const auto& q : task.need) take(q, "", 1.0);
    for (const auto& [q, rule] : conv) take(q, rule, p.rule_weight);
    if (row.hits.empty()) continue;
    const auto all = task.need.size();
    row.level = needs == 0 ? "conv" : exact == all ? "exact" : unguarded == all ? "plugin" : hit == all ? "guarded" : "partial";
    static constexpr const char* kTrust[] = {"code", "requirement", "test", "human"};
    row.trust = kTrust[trust];
    for (const auto& g : task.given) {
      const auto m = s.best(subjects[i], g, task.context);
      if (m && strong(m->level)) row.given.push_back(g.str());
    }
    r.rows.push_back(std::move(row));
  }
  std::ranges::sort(r.rows, [&](const Row& a, const Row& b) {
    return std::tuple(-whole(a.score), level_rank(a.level), -trust_rank(a.trust), std::string_view(subjects[a.subject].id)) <
           std::tuple(-whole(b.score), level_rank(b.level), -trust_rank(b.trust), std::string_view(subjects[b.subject].id));
  });
  for (std::size_t i = 0; i < r.rows.size();) {
    auto j = i;
    while (j < r.rows.size() && whole(r.rows[j].score) == whole(r.rows[i].score)) ++j;
    for (auto k = i; k < j; ++k) r.rows[k].first = i + 1, r.rows[k].last = j;
    i = j;
  }

  // Homes: which claims of the task a candidate covers by itself, then the smallest sets that cover all of them.
  Homes homes(words, task.need, [&](std::size_t row, const Claim& q) {
    const auto m = s.best(subjects[r.rows[row].subject], q, task.context);
    return m && strong(m->level) && (p.guarded || m->guard.factor >= 1.0);
  });
  std::size_t candidates = r.rows.size();
  if (p.candidates != 0 && candidates > p.candidates) candidates = r.rows[p.candidates - 1].last;
  for (const auto& set : homes.find(candidates, p.max_set, p.max_homes)) {
    std::vector<std::size_t> h;
    for (const auto row : set) h.push_back(r.rows[row].subject);
    r.homes.push_back(std::move(h));
  }
  r.cut = homes.cut();
  for (const auto i : homes.never(r.rows.size())) r.uncovered.push_back(task.need[i]);
  if (p.closure) r.closure = closure(s, r, live);
  return r;
}

}  // namespace kk::guarantees
