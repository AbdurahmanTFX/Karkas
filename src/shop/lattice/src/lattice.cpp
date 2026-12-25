#include "kk/shop/lattice.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/guarantees/entail.hpp"
#include "kk/guarantees/task.hpp"

namespace kk::shop {

using project::Claim;
using project::Words;

namespace {

constexpr std::size_t kStates = 400;  // half-made choices kept at a time
constexpr std::size_t kNear = 3;      // claims shown for a need nobody gives

// Every condition `have` holds under is one of the situation's.
bool holds_in(const Words& words, const Claim& have, const std::vector<std::string>& situation) {
  const auto g = guarantees::guard(words, have.when, situation);
  return g && g->foreign.empty();
}

// `special` says the same about a kind of the things `general` speaks of.
bool is_kind(const Words& words, const Claim& special, const Claim& general) {
  if (special.args.size() != general.args.size()) return false;
  const auto kin = special.pred == general.pred ? project::Kinship::Same : words.kinship(special.pred, general.pred);
  if (kin != project::Kinship::Same && kin != project::Kinship::Sub) return false;
  for (std::size_t i = 0; i < special.args.size(); ++i) {
    if (!words.sub(special.args[i], general.args[i])) return false;
  }
  return holds_in(words, special, general.when);
}

std::optional<Fit> fit(const Words& words, const Claim& have, const Claim& need) {
  if (have == need) return Fit::Exact;
  if (guarantees::meets(words, have, need)) return Fit::Stronger;
  if (is_kind(words, have, need)) return Fit::Kind;
  return guarantees::claim_level(words, have, need) ? std::optional(Fit::Near) : std::nullopt;
}

using Blocks = std::set<std::string>;

// The search for the smallest sets of blocks that give every need, one need after the other: a set that gives it already stays as it is,
// any other one grows by each node that does; a set that holds another one is dropped.
struct Search {
  const Catalogue& c;
  std::vector<const Node*> choices;      // the nodes to choose from
  std::map<std::string, Blocks> brings;  // each of them -> itself and what it takes

  Search(const Catalogue& catalogue, const std::function<bool(const Node&)>& may) : c(catalogue) {
    for (const auto& n : c.nodes) {
      if (!n.block || (may && !may(n))) continue;
      choices.push_back(&n);
      for (const auto* t : with_taken(c, n)) brings[n.id].insert(t->id);
    }
  }

  // The best guarantee of each node for a need: of the same kind as asked where somebody has that, else for one kind of it. What comes with
  // a node and may not be chosen itself gives through it.
  [[nodiscard]] std::map<std::string, Cover> givers(const Claim& need) const {
    std::map<std::string, Cover> strict, kinds;
    for (const auto* n : choices) {
      std::optional<Cover> best;
      for (const auto& id : brings.at(n->id)) {
        if (id != n->id && brings.contains(id)) continue;
        const auto cover = cover_of(c, *c.find(id), need);
        if (cover && (!best || cover->fit < best->fit)) best = cover;
      }
      if (best && best->fit != Fit::Near) (best->fit == Fit::Kind ? kinds : strict).emplace(n->id, *best);
    }
    return strict.empty() ? kinds : strict;
  }

  [[nodiscard]] std::vector<Cover> near(const Claim& need) const {
    std::vector<std::pair<guarantees::Level, Cover>> found;
    for (const auto* n : choices) {
      for (const auto& g : n->block->gives) {
        if (const auto level = guarantees::claim_level(c.words, g.claim, need)) found.emplace_back(*level, Cover{need, n->id, g.ref(), g.claim, Fit::Near});
      }
    }
    std::ranges::stable_sort(found, {}, &std::pair<guarantees::Level, Cover>::first);
    std::vector<Cover> out;
    for (std::size_t i = 0; i < std::min(found.size(), kNear); ++i) out.push_back(std::move(found[i].second));
    return out;
  }

  static void keep_smallest(std::vector<Blocks>& sets) {
    std::ranges::sort(sets, [](const Blocks& a, const Blocks& b) { return std::pair(a.size(), std::cref(a).get()) < std::pair(b.size(), std::cref(b).get()); });
    std::vector<Blocks> out;
    for (auto& s : sets) {
      if (std::ranges::none_of(out, [&](const Blocks& smaller) { return std::ranges::includes(s, smaller); })) out.push_back(std::move(s));
    }
    sets = std::move(out);
  }
};

Option option_of(const Search& s, const Blocks& set, const std::vector<std::map<std::string, Cover>>& givers) {
  Option o;
  std::set<std::string> asked;
  for (const auto& of : givers) {
    const Cover* best = nullptr;
    for (const auto& [node, cover] : of) {
      if (set.contains(node) && (best == nullptr || cover.fit < best->fit)) best = &cover;
    }
    if (best == nullptr) continue;
    asked.insert(best->give);
    o.covers.push_back(*best);
  }
  for (const auto& id : set) {
    // What comes along with another one may be no choice itself.
    const bool taken = std::ranges::any_of(set, [&](const std::string& other) { return other != id && s.brings.contains(other) && s.brings.at(other).contains(id); });
    if (!taken) o.nodes.push_back(id);
  }
  for (const auto& id : o.nodes) {
    for (const auto* n : with_taken(s.c, *s.c.find(id))) {
      if (std::ranges::find(o.blocks, n->id) == o.blocks.end()) o.blocks.push_back(n->id);
    }
  }
  for (const auto& id : o.blocks) {
    for (const auto& g : s.c.find(id)->block->gives) {
      if (!asked.contains(g.ref())) o.also.push_back(g.ref());
    }
  }
  return o;
}

// The nearest words both are kinds of; nothing when they have none in common.
std::optional<std::string> common_word(const Words& words, const std::string& a, const std::string& b) {
  std::set<std::string> seen;
  for (std::vector<std::string> level{a}; !level.empty();) {
    std::vector<std::string> next;
    std::ranges::sort(level);
    for (const auto& w : level) {
      if (words.sub(b, w)) return w;
      const auto* word = words.find(w);
      if (word == nullptr) continue;
      for (const auto& up : word->is) {
        if (seen.insert(up).second) next.push_back(up);
      }
    }
    level = std::move(next);
  }
  return std::nullopt;
}

// What two guarantees have in common, in general words: the same is done, in the same situation or by one of them always.
std::optional<Claim> common_claim(const Words& words, const Claim& a, const Claim& b) {
  if (a.args.size() != b.args.size()) return std::nullopt;
  const auto kin = a.pred == b.pred ? project::Kinship::Same : words.kinship(a.pred, b.pred);
  if (kin == project::Kinship::None || kin == project::Kinship::Sibling) return std::nullopt;
  Claim out;
  out.pred = kin == project::Kinship::Sub ? b.pred : a.pred;
  if (holds_in(words, a, b.when)) out.when = b.when;
  else if (holds_in(words, b, a.when)) out.when = a.when;
  else return std::nullopt;
  for (std::size_t i = 0; i < a.args.size(); ++i) {
    auto w = common_word(words, a.args[i], b.args[i]);
    if (!w) return std::nullopt;
    out.args.push_back(std::move(*w));
  }
  return out;
}

// Everything two nodes of the catalogue have in common, each with the guarantees that say so.
std::map<Claim, std::map<std::string, std::string>> shared_claims(const Catalogue& c) {
  std::vector<std::pair<const Node*, const project::Give*>> gives;
  for (const auto& n : c.nodes) {
    if (!n.block) continue;
    for (const auto& g : n.block->gives) gives.emplace_back(&n, &g);
  }
  std::map<Claim, std::map<std::string, std::string>> out;
  for (std::size_t i = 0; i < gives.size(); ++i) {
    for (std::size_t j = i + 1; j < gives.size(); ++j) {
      if (gives[i].first == gives[j].first) continue;
      if (auto claim = common_claim(c.words, gives[i].second->claim, gives[j].second->claim)) out[*claim];
    }
  }
  for (auto& [claim, of] : out) {
    for (const auto& [node, give] : gives) {
      if (is_kind(c.words, give->claim, claim)) of.emplace(node->id, give->ref());
    }
  }
  return out;
}

// What all of `nodes` share; a claim that only says another one in more general words is left out.
Family family_of(const Words& words, const std::map<Claim, std::map<std::string, std::string>>& claims, const std::set<std::string>& nodes) {
  Family f;
  f.nodes.assign(nodes.begin(), nodes.end());
  for (const auto& [claim, of] : claims) {
    if (!std::ranges::all_of(nodes, [&](const std::string& n) { return of.contains(n); })) continue;
    Shared s;
    s.claim = claim;
    for (const auto& n : nodes) s.gives.push_back(of.at(n));
    f.shares.push_back(std::move(s));
  }
  std::vector<Shared> special;
  for (const auto& s : f.shares) {
    const bool said = std::ranges::any_of(f.shares, [&](const Shared& o) { return o.claim != s.claim && is_kind(words, o.claim, s.claim) && !is_kind(words, s.claim, o.claim); });
    if (!said) special.push_back(s);
  }
  f.shares = std::move(special);
  return f;
}

}  // namespace

std::string_view to_string(Fit f) {
  switch (f) {
    case Fit::Exact: return "exact";
    case Fit::Stronger: return "stronger";
    case Fit::Kind: return "kind";
    case Fit::Near: return "near";
  }
  return "";
}

std::optional<Cover> cover_of(const Catalogue& c, const Node& n, const Claim& need) {
  std::optional<Cover> best;
  if (!n.block) return best;
  for (const auto& g : n.block->gives) {
    const auto f = fit(c.words, g.claim, need);
    if (f && (!best || *f < best->fit)) best = Cover{need, n.id, g.ref(), g.claim, *f};
  }
  return best;
}

Result<Claim> need_of(const Catalogue& c, std::string_view text) {
  if (const auto ref = project::parse_claim_ref(base::trim(text)); ref && ref->letter == 'G') {
    const auto* n = c.find(ref->part);
    if (n != nullptr && n->block) {
      for (const auto& g : n->block->gives) {
        if (g.id == ref->id) return g.claim;
      }
    }
    return fail("shop", fmt::format("no node has the guarantee {} (karkas shop show <node>)", base::trim(text)));
  }
  auto claim = project::parse_claim(text);
  if (!claim) return fail("shop", fmt::format("'{}' is no claim: {}", text, claim.error().message));
  guarantees::Task t;
  t.need = {*claim};
  if (const auto wrong = guarantees::check_task(c.words, t); !wrong.empty()) return fail("shop", base::join(wrong, "; "));
  return claim;
}

Choice pick(const Catalogue& c, const std::vector<Claim>& needs, std::size_t most, const std::function<bool(const Node&)>& may) {
  const Search s(c, may);
  Choice out;
  std::vector<std::map<std::string, Cover>> givers;
  std::vector<Blocks> sets{{}};
  for (const auto& need : needs) {
    auto of = s.givers(need);
    if (of.empty()) {
      out.open.push_back(need);
      for (auto& n : s.near(need)) out.closest.push_back(std::move(n));
      continue;
    }
    std::vector<Blocks> next;
    for (const auto& set : sets) {
      if (std::ranges::any_of(of, [&](const auto& g) { return set.contains(g.first); })) {
        next.push_back(set);
        continue;
      }
      for (const auto& [node, cover] : of) {
        auto more = set;
        more.insert(s.brings.at(node).begin(), s.brings.at(node).end());
        next.push_back(std::move(more));
      }
    }
    Search::keep_smallest(next);
    if (next.size() > kStates) {
      next.resize(kStates);
      out.cut = true;
    }
    sets = std::move(next);
    givers.push_back(std::move(of));
  }
  if (givers.empty()) return out;
  for (const auto& set : sets) out.options.push_back(option_of(s, set, givers));
  const auto worth = [](const Option& o) {
    return std::tuple(o.blocks.size(), std::ranges::count(o.covers, Fit::Kind, &Cover::fit), o.also.size(), std::cref(o.nodes).get());
  };
  std::ranges::sort(out.options, [&](const Option& a, const Option& b) { return worth(a) < worth(b); });
  if (out.options.size() > most) {
    out.options.resize(most);
    out.cut = true;
  }
  return out;
}

Family common(const Catalogue& c, const std::vector<std::string>& nodes) {
  const std::set<std::string> of(nodes.begin(), nodes.end());
  if (of.size() < 2) return {{of.begin(), of.end()}, {}};
  return family_of(c.words, shared_claims(c), of);
}

std::vector<Family> families(const Catalogue& c) {
  const auto claims = shared_claims(c);
  // Every set of nodes that some of the claims single out together.
  std::set<std::set<std::string>> sets;
  for (const auto& [claim, of] : claims) {
    std::set<std::string> nodes;
    for (const auto& [node, give] : of) nodes.insert(node);
    std::vector<std::set<std::string>> more{nodes};
    for (const auto& other : sets) {
      std::set<std::string> both;
      std::ranges::set_intersection(other, nodes, std::inserter(both, both.end()));
      if (both.size() >= 2) more.push_back(std::move(both));
    }
    sets.insert(more.begin(), more.end());
  }
  std::vector<Family> out;
  for (const auto& nodes : sets) {
    if (nodes.size() >= 2) out.push_back(family_of(c.words, claims, nodes));
  }
  std::ranges::sort(out, [](const Family& a, const Family& b) { return std::pair(b.nodes.size(), std::cref(a.nodes).get()) < std::pair(a.nodes.size(), std::cref(b.nodes).get()); });
  return out;
}

}  // namespace kk::shop
