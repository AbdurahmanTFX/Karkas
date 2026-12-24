#include <fmt/format.h>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/project/words.hpp"

namespace kk::project {

namespace {

constexpr std::size_t kManyGuarantees = 25;  // of one part (docs/adr/0095)

struct Checker {
  const Words& w;
  std::vector<FormulaIssue> out;
  std::set<std::string> unknown;  // an unknown word is said once

  void add(std::string code, char severity, std::string message, int line, int col = 1) {
    out.push_back({std::move(code), severity, std::move(message), line, col});
  }

  [[nodiscard]] std::string hint(const std::string& name) const {
    const auto near = w.nearest(name);
    return near.empty() ? std::string() : fmt::format(" (is it {}?)", near);
  }

  void word(const std::string& name, bool condition, const Claim& c, int line, int col) {
    const auto* x = w.find(name);
    if (x == nullptr) {
      if (unknown.insert(name).second) {
        add("G03", 'E', fmt::format("unknown {} '{}' in {}{}: {} has no line for it", condition ? "condition" : "word", name, c.str(), hint(name), kWordsFile), line, col);
      }
    } else if (x->condition != condition) {
      add("G04", 'E', condition ? fmt::format("'{}' in {} is a type: only a condition stands after @", name, c.str())
                                : fmt::format("'{}' in {} is a condition: it stands after @, not among the words of a predicate", name, c.str()),
          line, col);
    }
  }

  void claim(const Claim& c, int line, int col) {
    const auto* p = w.predicate(c.pred);
    if (p == nullptr) {
      if (unknown.insert(c.pred + "(").second) add("G01", 'E', fmt::format("unknown predicate '{}'{}", c.pred, hint(c.pred)), line, col);
    } else if (p->roles.size() != c.args.size()) {
      add("G02", 'E', fmt::format("{} takes {} word{}, {} has {}", c.pred, p->roles.size(), p->roles.size() == 1 ? "" : "s", c.str(), c.args.size()), line, col);
    }
    for (const auto& a : c.args) word(a, false, c, line, col);
    for (const auto& a : c.when) word(a, true, c, line, col);
  }

  std::vector<FormulaIssue> done() {
    std::ranges::stable_sort(out, {}, &FormulaIssue::line);
    return std::move(out);
  }
};

// Names that lead back to themselves; of each circle the first one in the file is said.
template <class Up>
std::vector<std::string> circles(const std::vector<std::string>& names, const Up& up) {
  std::vector<std::string> out;
  std::set<std::string> said;
  for (const auto& start : names) {
    if (said.contains(start)) continue;
    std::set<std::string> seen;
    std::vector<std::string> open{start};
    bool back = false;
    while (!open.empty()) {
      const auto at = std::move(open.back());
      open.pop_back();
      for (const auto& next : up(at)) {
        back = back || next == start;
        if (seen.insert(next).second) open.push_back(next);
      }
    }
    if (!back) continue;
    out.push_back(start);
    // Whoever is reached from here and reaches here is in the same circle.
    for (const auto& x : seen) {
      std::set<std::string> from{x};
      std::vector<std::string> todo{x};
      while (!todo.empty()) {
        const auto at = std::move(todo.back());
        todo.pop_back();
        for (const auto& next : up(at)) {
          if (from.insert(next).second) todo.push_back(next);
        }
      }
      if (from.contains(start)) said.insert(x);
    }
  }
  return out;
}

}  // namespace

std::vector<FormulaIssue> check_words(const Words& w) {
  Checker c{w, {}, {}};
  const auto& d = w.own();
  std::map<std::string, const Word*> words;
  std::vector<std::string> names;
  for (const auto& x : d.words) {
    if (!words.emplace(x.name, &x).second) c.add("G05", 'E', fmt::format("'{}' is written twice", x.name), x.line);
    else names.push_back(x.name);
  }
  for (const auto& x : d.words) {
    auto known = [&](const std::string& name) -> const Word* {
      const auto it = words.find(name);
      if (it != words.end()) return it->second;
      c.add("G09", 'E', fmt::format("'{}' names '{}', which has no line{}", x.name, name, c.hint(name)), x.line);
      return nullptr;
    };
    for (const auto& up : x.is) {
      if (const auto* p = known(up); p != nullptr && p->condition != x.condition) {
        c.add("G10", 'E', fmt::format("'{}' is a {}, it cannot be a kind of the {} '{}'", x.name, x.condition ? "condition" : "type", p->condition ? "condition" : "type", up), x.line);
      }
    }
    for (const auto& up : x.of) {
      if (const auto* p = known(up); p != nullptr && p->condition) c.add("G10", 'E', fmt::format("'{}' cannot be a part of the condition '{}'", x.name, up), x.line);
    }
    for (const auto& other : x.excludes) {
      const auto* p = known(other);
      if (p != nullptr && !p->condition) c.add("G10", 'E', fmt::format("'{}' excludes '{}', which is no condition", x.name, other), x.line);
      else if (p != nullptr && (w.sub(x.name, other) || w.sub(other, x.name))) {
        c.add("G10", 'E', fmt::format("'{}' excludes '{}' and one of them is a kind of the other", x.name, other), x.line);
      }
    }
  }
  const auto circle = circles(names, [&](const std::string& at) {
    const auto it = words.find(at);
    std::vector<std::string> up;
    if (it != words.end()) {
      up = it->second->is;
      up.insert(up.end(), it->second->of.begin(), it->second->of.end());
    }
    return up;
  });
  for (const auto& name : circle) c.add("G08", 'E', fmt::format("'{}' is a kind or a part of itself", name), words[name]->line);

  std::set<std::string> preds;
  std::vector<std::string> pred_names;
  for (const auto& p : d.predicates) {
    if (!preds.insert(p.name).second) c.add("G05", 'E', fmt::format("the predicate '{}' is written twice", p.name), p.line);
    else pred_names.push_back(p.name);
    for (const auto& up : p.is) {
      const auto* q = w.predicate(up);
      if (q == nullptr) c.add("G01", 'E', fmt::format("'{}' names the predicate '{}', which has no line{}", p.name, up, c.hint(up)), p.line);
      else if (q->roles.size() != p.roles.size()) {
        c.add("G02", 'E', fmt::format("{} cannot be a kind of {}: they take a different number of words", p.signature(), q->signature()), p.line);
      }
    }
  }
  for (const auto& name : circles(pred_names, [&](const std::string& at) {
         const auto* p = w.predicate(at);
         return p == nullptr ? std::vector<std::string>{} : p->is;
       })) {
    c.add("G08", 'E', fmt::format("the predicate '{}' is a kind of itself", name), w.predicate(name)->line);
  }
  std::set<std::string> areas, rules;
  for (const auto& a : d.areas) {
    if (!areas.insert(a.name).second) c.add("G05", 'E', fmt::format("the area '{}' is written twice", a.name), a.line);
  }
  for (const auto& r : d.rules) {
    if (!rules.insert(r.id).second) c.add("G05", 'E', fmt::format("the rule {} is written twice", r.id), r.line);
    c.claim(r.when, r.line, 1);
    for (const auto& x : r.expect) c.claim(x, r.line, 1);
  }
  return c.done();
}

std::vector<FormulaIssue> check_formula(const Words& w, const Block& b) {
  Checker c{w, {}, {}};
  for (const auto& a : b.areas) {
    for (const auto* list : {&a.defines, &a.implements}) {
      for (const auto& name : *list) {
        if (!w.has_area(name)) c.add("G11", 'E', fmt::format("unknown area '{}': {} has no line for it", name, kWordsFile), a.line, a.col);
      }
    }
  }
  std::map<std::string, std::string> owner;
  for (const auto& p : b.parts) {
    for (const auto& u : p.units) {
      const auto [it, fresh] = owner.emplace(u, p.name);
      if (!fresh) c.add("G06", 'E', fmt::format("'{}' belongs to two parts: {} and {}", u, it->second, p.name), p.line, p.col);
    }
  }
  std::set<std::string> ids;
  auto head = [&](const std::string& part, const std::string& ref, int line, int col) {
    if (b.part(part) == nullptr) c.add("G06", 'E', fmt::format("{} belongs to the part '{}', and the card has no such part", ref, part), line, col);
    if (!ids.insert(ref).second) c.add("G05", 'E', fmt::format("{} is written twice", ref), line, col);
  };
  for (const auto& n : b.needs) head(n.part, n.ref(), n.line, n.col);
  for (const auto& g : b.gives) head(g.part, g.ref(), g.line, g.col);
  std::map<std::string, std::pair<std::size_t, std::size_t>> count;  // part → guarantees, those for callers
  for (const auto& g : b.gives) {
    c.claim(g.claim, g.line, g.col);
    ++count[g.part].first;
    if (!g.inner) ++count[g.part].second;
    if (g.trust == "code" && g.evidence.empty()) {
      c.add("G20", 'W', fmt::format("{} {} names no evidence (ev=<function>)", g.ref(), g.claim.str()), g.line, g.col);
    }
    if (g.rely.empty()) continue;
    auto r = parse_rely(g.rely, g.part);
    if (!r) {
      c.add("G07", 'E', fmt::format("{}: {}", g.ref(), r.error().message), g.line, g.col);
      continue;
    }
    for (const auto& x : r->refs()) {
      if (!x.block.empty() || ids.contains(x.str())) continue;
      if (x.part == g.part) c.add("G07", 'E', fmt::format("{} relies on {}, which the part does not have", g.ref(), x.str()), g.line, g.col);
      else c.add("G23", 'W', fmt::format("{} relies on {}, which is not on the card any more", g.ref(), x.str()), g.line, g.col);
    }
  }
  for (const auto& n : b.needs) {
    c.claim(n.claim, n.line, n.col);
    const auto by = parse_claim_ref(n.by);
    if (by && by->block.empty() && !ids.contains(by->str())) {
      c.add("G23", 'W', fmt::format("{} is met by {}, which is not on the card any more", n.ref(), n.by), n.line, n.col);
    }
  }
  for (const auto& p : b.proofs) {
    if (!ids.contains(p.ref())) c.add("G06", 'E', fmt::format("the test \"{}\" checks {}, which the card does not have", p.test, p.ref()), p.line, p.col);
  }
  for (const auto& p : b.parts) {
    const auto [all, outward] = count[p.name];
    if (!p.code.empty() && outward == 0) c.add("G21", 'W', fmt::format("the part '{}' has no guarantee for its callers", p.name), p.line, p.col);
    if (all > kManyGuarantees) c.add("G22", 'W', fmt::format("the part '{}' has {} guarantees (more than {}): is it one thing?", p.name, all, kManyGuarantees), p.line, p.col);
  }
  return c.done();
}

}  // namespace kk::project
