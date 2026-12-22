// The search against a second one, written straight from the definitions (appendix A of the plan, ADR 0095) without a thought
// for speed: a thousand random dictionaries, cards and tasks have to give the same answer.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/guarantees/search.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;
using project::Claim;

namespace {

struct World {
  std::vector<std::string> types, conds;
  std::map<std::string, std::set<std::string>> is, of, excludes;            // as they are written
  std::map<std::string, std::vector<char>> roles;                          // predicate → i, o, v
  std::map<std::string, std::set<std::string>> pred_is;
  std::string ksl;
};

struct Oracle {
  const World& w;

  bool reach(const std::map<std::string, std::set<std::string>>& up, const std::string& a, const std::string& b) const {
    if (a == b) return true;
    const auto it = up.find(a);
    return it != up.end() && std::ranges::any_of(it->second, [&](const std::string& x) { return reach(up, x, b); });
  }
  bool sub(const std::string& a, const std::string& b) const { return reach(w.is, a, b); }
  // A step up by `is` or `of`, at least one of them `of`.
  bool within(const std::string& a, const std::string& b, bool part = false) const {
    if (a == b) return part;
    if (const auto it = w.is.find(a); it != w.is.end() && std::ranges::any_of(it->second, [&](const auto& x) { return within(x, b, part); })) return true;
    const auto it = w.of.find(a);
    return it != w.of.end() && std::ranges::any_of(it->second, [&](const auto& x) { return within(x, b, true); });
  }
  bool excluded(const std::string& a, const std::string& b) const {
    for (const auto& [x, against] : w.excludes) {
      for (const auto& y : against) {
        if ((sub(a, x) && sub(b, y)) || (sub(a, y) && sub(b, x))) return true;
      }
    }
    return false;
  }
  char kin(const std::string& p, const std::string& q) const {  // same, sub, up, sibling, none
    if (p == q) return '=';
    if (reach(w.pred_is, p, q)) return '<';
    if (reach(w.pred_is, q, p)) return '>';
    for (const auto& [c, _] : w.roles) {
      if (reach(w.pred_is, p, c) && reach(w.pred_is, q, c)) return '~';
    }
    return '!';
  }

  struct M {
    Level level;
    double factor;
    int held;
    std::vector<std::string> foreign;
    const Offer* via;
  };
  std::optional<Level> level(const Claim& have, const Claim& want) const {
    if (have.args.size() != want.args.size()) return std::nullopt;
    const char k = kin(have.pred, want.pred);
    if (k == '!') return std::nullopt;
    const auto& roles = w.roles.at(k == '<' ? want.pred : have.pred);
    std::set<std::string> r;
    for (std::size_t i = 0; i < have.args.size(); ++i) {
      const auto &a = have.args[i], &b = want.args[i];
      const char role = roles[i];
      if (a == b) r.insert("eq");
      else if (sub(b, a)) r.insert(role == 'i' ? "stronger" : "weaker");
      else if (sub(a, b)) r.insert(role == 'o' ? "stronger" : "weaker");
      else if (within(a, b) && role != 'v') r.insert("part");
      else return std::nullopt;
    }
    const auto only = [&](std::set<std::string> of) { return std::ranges::includes(of, r); };
    if (k == '=' && only({"eq"})) return Level::Exact;
    if ((k == '=' || k == '<') && only({"eq", "stronger"})) return Level::Plugin;
    if ((k == '=' || k == '<') && only({"eq", "stronger", "part"})) return Level::Part;
    if (k != '~' && only({"eq", "stronger", "weaker"})) return Level::Weaker;
    if (k == '~' && only({"eq", "stronger", "weaker"})) return Level::Related;
    return std::nullopt;
  }
  std::optional<M> best(const Subject& s, const Claim& q, const std::vector<std::string>& context) const {
    std::set<std::string> c(context.begin(), context.end());
    c.insert(q.when.begin(), q.when.end());
    std::optional<M> out;
    double best_value = 0;
    std::tuple<int, bool> rest;
    for (const auto& o : s.gives) {
      double factor = 1;
      int held = 0;
      bool blocked = false;
      std::vector<std::string> foreign;
      for (const auto& x : o.claim.when) {
        if (std::ranges::any_of(c, [&](const auto& y) { return excluded(x, y); })) blocked = true;
        if (std::ranges::any_of(c, [&](const auto& y) { return sub(y, x); })) {
          ++held;
          continue;
        }
        foreign.push_back(x);
        factor *= std::ranges::any_of(c, [&](const auto& y) { return sub(x, y); }) ? 0.7 : 0.5;
      }
      const auto l = level(o.claim, q);
      if (blocked || !l) continue;
      static const std::map<Level, double> kWeight = {{Level::Exact, 1.0}, {Level::Plugin, 0.9}, {Level::Part, 0.6}, {Level::Weaker, 0.4}, {Level::Related, 0.3}};
      const double value = kWeight.at(*l) * factor;
      const std::tuple now(held, !o.inner);
      if (out && (value < best_value - 1e-9 || (std::abs(value - best_value) < 1e-9 && now <= rest))) continue;
      best_value = value;
      rest = now;
      out = M{*l, factor, held, foreign, &o};
    }
    return out;
  }
  double worth(const M& m) const {
    static const std::map<Level, double> kWeight = {{Level::Exact, 1.0}, {Level::Plugin, 0.9}, {Level::Part, 0.6}, {Level::Weaker, 0.4}, {Level::Related, 0.3}};
    return kWeight.at(m.level) * m.factor + 0.1 * m.held;
  }

  struct R {
    std::size_t subject;
    double score;
    std::string level;
    std::size_t first = 0, last = 0;
  };
  std::vector<R> rank(const std::vector<Subject>& all, const Task& t, const std::vector<Claim>& conv) const {
    std::vector<R> out;
    for (std::size_t i = 0; i < all.size(); ++i) {
      if (std::ranges::any_of(all[i].defines, [&](const auto& a) { return std::ranges::find(t.preserve, a) != t.preserve.end(); })) continue;
      double score = 0;
      int needs = 0, exact = 0, fits = 0, open = 0;
      bool any = false;
      for (const auto& q : t.need) {
        const auto m = best(all[i], q, t.context);
        if (!m) continue;
        any = true;
        ++needs;
        score += worth(*m);
        if (m->level == Level::Exact || m->level == Level::Plugin) (m->factor >= 1.0 ? fits : open)++;
        if (m->level == Level::Exact && m->factor >= 1.0) ++exact;
      }
      for (const auto& q : conv) {
        if (const auto m = best(all[i], q, t.context)) {
          any = true;
          score += 0.5 * worth(*m);
        }
      }
      if (!any) continue;
      const int n = static_cast<int>(t.need.size());
      out.push_back({i, score, needs == 0 ? "conv" : exact == n ? "exact" : fits == n ? "plugin" : fits + open == n ? "guarded" : "partial"});
    }
    for (auto& r : out) {
      for (const auto& x : out) {
        if (x.score > r.score + 1e-7) ++r.first;
        if (x.score > r.score - 1e-7) ++r.last;
      }
      ++r.first;
    }
    static const std::vector<std::string> kLevels = {"exact", "plugin", "guarded", "partial", "conv"};
    std::ranges::sort(out, [&](const R& a, const R& b) {
      const auto la = std::ranges::find(kLevels, a.level), lb = std::ranges::find(kLevels, b.level);
      return std::tie(a.first, la, all[a.subject].id) < std::tie(b.first, lb, all[b.subject].id);
    });
    return out;
  }

  bool covered(const std::vector<Subject>& all, const std::set<std::size_t>& set, const Claim& q, const Task& t, int depth) const {
    for (const auto i : set) {
      const auto m = best(all[i], q, t.context);
      if (m && (m->level == Level::Exact || m->level == Level::Plugin)) return true;
    }
    if (depth == 0) return false;
    std::vector<std::string> parts;
    for (const auto& [x, wholes] : w.of) {
      if (wholes.contains(q.args.front())) parts.push_back(x);
    }
    return !parts.empty() && std::ranges::all_of(parts, [&](const auto& p) {
      auto v = q;
      v.args.front() = p;
      return covered(all, set, v, t, depth - 1);
    });
  }
  std::vector<std::vector<std::size_t>> homes(const std::vector<Subject>& all, const std::vector<R>& rows, const Task& t) const {
    std::size_t n = rows.size();
    if (n > 12) n = rows[11].last;
    std::vector<std::vector<std::size_t>> out;  // places
    for (std::size_t size = 1; size <= 4; ++size) {
      std::vector<bool> pick(n);
      std::fill(pick.begin(), pick.begin() + static_cast<std::ptrdiff_t>(std::min(size, n)), true);
      if (size > n) break;
      do {
        std::vector<std::size_t> places;
        std::set<std::size_t> set;
        for (std::size_t i = 0; i < n; ++i) {
          if (pick[i]) places.push_back(i), set.insert(rows[i].subject);
        }
        if (std::ranges::any_of(out, [&](const auto& h) { return std::ranges::includes(places, h); })) continue;
        if (std::ranges::all_of(t.need, [&](const Claim& q) { return covered(all, set, q, t, 4); })) out.push_back(places);
        if (out.size() == 20) return out;
      } while (std::prev_permutation(pick.begin(), pick.end()));
    }
    return out;
  }
};

class Dice {
 public:
  explicit Dice(unsigned seed) : r_(seed) {}
  std::size_t below(std::size_t n) { return static_cast<std::size_t>(r_() % n); }
  bool often(unsigned percent) { return r_() % 100 < percent; }
  const std::string& of(const std::vector<std::string>& v) { return v[below(v.size())]; }

 private:
  std::mt19937 r_;
};

World world(Dice& d) {
  World w;
  for (int i = 0; i < 8; ++i) {
    const auto name = "t" + std::to_string(i);
    std::string line = "type " + name;
    for (int k = 0; k < 2 && i > 0; ++k) {  // parents only among the earlier ones: no circles
      const auto& up = d.of(w.types);
      if (d.often(40) && !w.of[name].contains(up) && w.is[name].insert(up).second) line += (w.is[name].size() == 1 ? " is=" : ",") + up;
    }
    if (i > 0 && d.often(35)) {
      const auto& whole = d.of(w.types);
      if (!w.is[name].contains(whole)) {
        w.of[name].insert(whole);
        line += " of=" + whole;
      }
    }
    w.types.push_back(name);
    w.ksl += line + "\n";
  }
  for (int i = 0; i < 4; ++i) {
    const auto name = "c" + std::to_string(i);
    std::string line = "cond " + name;
    if (i > 0 && d.often(50)) {
      const auto& up = d.of(w.conds);
      w.is[name].insert(up);
      line += " is=" + up;
    }
    if (i > 0 && d.often(40)) {
      const auto& other = d.of(w.conds);
      Oracle o{w};
      if (!o.sub(name, other)) {
        w.excludes[name].insert(other);
        line += " not=" + other;
      }
    }
    w.conds.push_back(name);
    w.ksl += line + "\n";
  }
  const std::vector<std::pair<std::string, std::string>> preds = {{"p0", "io"}, {"p1", "io"}, {"p2", "vi"}, {"p3", "i"}, {"p4", "o"}, {"p5", "v"}};
  for (const auto& [name, roles] : preds) {
    w.roles[name] = {roles.begin(), roles.end()};
    std::string args;
    for (const char c : roles) args += (args.empty() ? "" : ", ") + std::string(c == 'i' ? "in" : c == 'o' ? "out" : "inv");
    std::string is;
    if (name == "p1" || name == "p2") is = "p0";
    if (name == "p4" && d.often(50)) is = "p3";
    if (!is.empty()) w.pred_is[name].insert(is);
    w.ksl += "pred " + name + "(" + args + ")" + (is.empty() ? "" : " is=" + is) + "\n";
  }
  w.ksl += "area a0\narea a1\n";
  return w;
}

Claim random_claim(const World& w, Dice& d, unsigned conditions) {
  auto it = w.roles.begin();
  std::advance(it, static_cast<std::ptrdiff_t>(d.below(w.roles.size())));
  Claim c;
  c.pred = it->first;
  for (std::size_t i = 0; i < it->second.size(); ++i) c.args.push_back(d.of(w.types));
  while (d.often(conditions)) {
    const auto& x = d.of(w.conds);
    if (std::ranges::find(c.when, x) == c.when.end()) c.when.push_back(x);
  }
  std::ranges::sort(c.when);
  return c;
}

}  // namespace

TEST_CASE("search: a thousand random projects give what the slow one says") {
  int rows = 0, homes = 0, supplies = 0;
  for (unsigned seed = 1; seed <= 1000; ++seed) {
    Dice d(seed);
    const auto w = world(d);
    const auto words = test::toy_words(w.ksl);
    std::vector<Subject> all;
    const auto n = 4 + d.below(12);
    for (std::size_t i = 0; i < n; ++i) {
      Subject s;
      s.id = "b" + std::to_string(10 + i) + ":p";
      const auto gives = 1 + d.below(5);
      for (std::size_t k = 1; k <= gives; ++k) s.gives.push_back({"G" + std::to_string(k), random_claim(w, d, 25), d.often(20), "code"});
      if (d.often(30)) s.needs.push_back({"A1", random_claim(w, d, 0), {}});
      if (d.often(20)) s.defines.push_back(d.often(50) ? "a0" : "a1");
      all.push_back(std::move(s));
    }
    Task t;
    const auto needs = 1 + d.below(3);
    for (std::size_t i = 0; i < needs; ++i) {
      // Mostly something a card says, or a near miss of it: random words alone meet too seldom.
      const auto& s = all[d.below(all.size())];
      auto q = d.often(70) ? s.gives[d.below(s.gives.size())].claim : random_claim(w, d, 15);
      if (d.often(40)) q.args[d.below(q.args.size())] = d.of(w.types);
      if (d.often(50)) q.when.clear();
      if (std::ranges::find(t.need, q) == t.need.end()) t.need.push_back(std::move(q));
    }
    if (d.often(40)) t.context.push_back(d.of(w.conds));
    if (d.often(20)) t.preserve.push_back("a0");

    const auto got = search(words, all, t);
    const Oracle o{w};
    const auto want = o.rank(all, t, {});
    CAPTURE(seed);
    CAPTURE(w.ksl);
    REQUIRE(got.rows.size() == want.size());
    for (std::size_t i = 0; i < want.size(); ++i) {
      CHECK(all[got.rows[i].subject].id == all[want[i].subject].id);
      CHECK(got.rows[i].score == doctest::Approx(want[i].score).epsilon(1e-9));
      CHECK(got.rows[i].level == want[i].level);
      CHECK(got.rows[i].first == want[i].first);
      CHECK(got.rows[i].last == want[i].last);
    }
    std::vector<std::vector<std::size_t>> want_homes;
    std::set<std::size_t> found;
    for (const auto& h : o.homes(all, want, t)) {
      want_homes.emplace_back();
      for (const auto place : h) want_homes.back().push_back(want[place].subject);
      found.insert(want_homes.back().begin(), want_homes.back().end());
    }
    CHECK(got.homes == want_homes);
    CHECK_FALSE(got.cut);
    for (const auto& r : want) {
      if (r.level == "exact" || r.level == "plugin" || r.level == "guarded") found.insert(r.subject);
    }
    std::set<std::string> want_supply;
    for (const auto i : found) {
      for (const auto& a : all[i].needs) {
        const bool about = std::ranges::any_of(t.need, [&](const Claim& q) { return std::ranges::any_of(q.args, [&](const auto& x) { return std::ranges::find(a.claim.args, x) != a.claim.args.end(); }); });
        if (!about) continue;
        for (std::size_t k = 0; k < all.size(); ++k) {
          if (found.contains(k) || std::ranges::any_of(all[k].defines, [&](const auto& x) { return std::ranges::find(t.preserve, x) != t.preserve.end(); })) continue;
          const auto m = o.best(all[k], a.claim, t.context);
          if (!m || (m->level != Level::Exact && m->level != Level::Plugin)) continue;
          want_supply.insert(all[i].id + " <- " + all[k].id);
          break;
        }
      }
    }
    std::set<std::string> got_supply;
    for (const auto& s : got.closure) got_supply.insert(s.to + " <- " + s.subject);
    CHECK(got_supply == want_supply);
    rows += static_cast<int>(want.size());
    homes += static_cast<int>(want_homes.size());
    supplies += static_cast<int>(want_supply.size());
  }
  // The random projects are not empty ones.
  CHECK(rows > 3000);
  CHECK(homes > 700);
  CHECK(supplies > 20);
}
