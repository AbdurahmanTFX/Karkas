#include "kk/guarantees/assembly.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/graph.hpp"
#include "kk/guarantees/entail.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/rely.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

using project::ClaimRef;
using project::Give;
using project::Need;

namespace {

std::string full(const PartNode& p, const std::string& ref) { return p.block + ":" + ref; }

// What a guarantee rests on; one that says nothing rests on every need of its part.
std::optional<project::Rely> rely_of(const PartNode& p, const Give& g) {
  if (!g.rely.empty()) {
    if (auto r = project::parse_rely(g.rely, g.part)) return *r;
  }
  if (p.needs.empty()) return std::nullopt;
  project::Rely all;
  all.op = project::Rely::Op::All;
  for (const auto* n : p.needs) {
    project::Rely one;
    one.ref = ClaimRef{"", n->part, 'A', n->id};
    all.args.push_back(std::move(one));
  }
  return all;
}

std::string full(const PartNode& p, const ClaimRef& ref) {
  auto r = ref;
  if (r.block.empty()) r.block = p.block;
  return r.str();
}

struct Builder {
  Assembly& a;

  void collect() {
    a.of_unit.assign(a.graph->units.size(), 0);
    for (const auto& b : a.schema->blocks) {
      const auto [first, last] = a.graph->of(b.id);
      if (!b.has_code() || (first == last && b.parts.empty())) continue;
      const auto of = parts_of(*a.graph, b);
      for (const auto& p : of.parts) {
        PartNode n;
        n.block = b.id;
        n.name = p.name;
        n.card = &b;
        n.declared = p.declared;
        n.units = p.units;
        n.lines = p.lines;
        for (const auto u : p.units) {
          a.of_unit[u] = a.parts.size();
          n.exported = n.exported || a.graph->units[u].exported;
        }
        for (const auto& g : b.gives) {
          if (g.part == p.name) n.gives.push_back(&g);
        }
        for (const auto& x : b.needs) {
          if (x.part == p.name) n.needs.push_back(&x);
        }
        a.parts.push_back(std::move(n));
      }
    }
    std::set<std::pair<std::size_t, std::size_t>> uses;
    for (const auto& e : a.graph->edges) {
      const auto from = a.of_unit[e.from], to = a.of_unit[e.to];
      if (from != to) uses.emplace(from, to);
    }
    for (const auto& [from, to] : uses) {
      a.parts[from].uses.push_back(to);
      a.parts[to].used_by.push_back(from);
    }
    for (auto& p : a.parts) std::ranges::sort(p.used_by);
  }

  void support() {
    for (std::size_t i = 0; i < a.parts.size(); ++i) {
      for (const auto* n : a.parts[i].needs) a.support.push_back(of_need(i, *n));
    }
  }

  Support of_need(std::size_t part, const Need& n) {
    Support s;
    s.part = part;
    s.need = &n;
    if (n.by == "outside") {
      s.met = Met::Outside;
    } else if (!n.by.empty()) {
      named(s, n);
    } else {
      bool unknown = false;
      for (const auto k : a.parts[part].uses) {
        unknown = unknown || a.parts[k].gives.empty();
        for (const auto* g : a.parts[k].gives) {
          if (!g->inner && meets(a.schema->words, g->claim, n.claim)) s.by.emplace_back(k, g);
        }
      }
      s.met = !s.by.empty() ? Met::Given : unknown ? Met::Unknown : Met::Nobody;
    }
    return s;
  }

  void named(Support& s, const Need& n) {
    const auto ref = project::parse_claim_ref(n.by);
    if (!ref) {
      s.met = a.schema->find(n.by) != nullptr ? Met::Trusted : Met::Broken;
      return;
    }
    s.met = Met::Broken;
    const auto part = a.find(ref->block.empty() ? a.parts[s.part].block : ref->block, ref->part);
    if (!part) return;
    for (const auto* g : a.parts[*part].gives) {
      if (g->id != ref->id) continue;
      s.by.emplace_back(*part, g);
      if (meets(a.schema->words, g->claim, n.claim)) s.met = Met::Named;
    }
  }

  // Guarantees that rest on each other: nothing under them says that the first of them is true.
  void circles() {
    std::map<std::string, int> at;
    std::vector<std::string> names;
    for (const auto& p : a.parts) {
      for (const auto* g : p.gives) {
        at.emplace(full(p, g->ref()), static_cast<int>(names.size()));
        names.push_back(full(p, g->ref()));
      }
    }
    std::map<std::string, std::vector<std::string>> given;  // a need → who gives it
    for (const auto& s : a.support) {
      if (s.met != Met::Given && s.met != Met::Named) continue;
      auto& by = given[full(a.parts[s.part], s.need->ref())];
      for (const auto& [part, g] : s.by) by.push_back(full(a.parts[part], g->ref()));
    }
    std::vector<std::pair<int, int>> edges;
    for (const auto& p : a.parts) {
      for (const auto* g : p.gives) {
        const auto rely = rely_of(p, *g);
        if (!rely) continue;
        const int from = at[full(p, g->ref())];
        for (const auto& r : rely->refs()) {
          const auto ref = full(p, r);
          for (const auto& to : r.letter == 'A' ? given[ref] : std::vector<std::string>{ref}) {
            if (const auto it = at.find(to); it != at.end()) edges.emplace_back(from, it->second);
          }
        }
      }
    }
    std::set<int> itself;
    for (const auto& [from, to] : edges) {
      if (from == to) itself.insert(from);
    }
    for (const auto& c : base::strong_components(base::make_digraph(static_cast<int>(names.size()), edges))) {
      if (c.size() < 2 && !itself.contains(c.front())) continue;
      std::vector<std::string> circle;
      for (const int v : c) circle.push_back(names[static_cast<std::size_t>(v)]);
      std::ranges::sort(circle);
      a.circles.push_back(std::move(circle));
    }
    std::ranges::sort(a.circles);
  }
};

}  // namespace

std::string_view to_string(Met m) {
  switch (m) {
    case Met::Given: return "given";
    case Met::Named: return "named";
    case Met::Outside: return "outside";
    case Met::Trusted: return "trusted";
    case Met::Unknown: return "unknown";
    case Met::Broken: return "broken";
    case Met::Nobody: return "nobody";
  }
  return "nobody";
}

Assembly assemble(const project::Schema& schema, const analysis::UnitGraph& graph) {
  Assembly a;
  a.schema = &schema;
  a.graph = &graph;
  Builder b{a};
  b.collect();
  b.support();
  b.circles();
  return a;
}

std::pair<std::size_t, std::size_t> Assembly::of(std::string_view block) const {
  const auto range = std::ranges::equal_range(parts, block, {}, &PartNode::block);
  return {static_cast<std::size_t>(range.begin() - parts.begin()), static_cast<std::size_t>(range.end() - parts.begin())};
}

std::optional<std::size_t> Assembly::find(std::string_view block, std::string_view part) const {
  const auto [first, last] = of(block);
  for (auto i = first; i < last; ++i) {
    if (parts[i].name == part) return i;
  }
  return std::nullopt;
}

std::optional<std::size_t> Assembly::find(std::string_view id) const {
  const auto at = id.find(':');
  return at == std::string_view::npos ? std::nullopt : find(id.substr(0, at), id.substr(at + 1));
}

std::vector<std::size_t> Assembly::visible(std::string_view scope) const {
  std::vector<std::size_t> used, offered;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto inside = [&](std::size_t k) { return scope.empty() || project::Schema::is_under(scope, parts[k].block); };
    if (!inside(i)) continue;
    const bool entry = parts[i].card->kind == project::BlockKind::Entry;
    if (entry || !std::ranges::all_of(parts[i].used_by, inside)) used.push_back(i);
    if (parts[i].exported) offered.push_back(i);
  }
  return used.empty() ? offered : used;
}

std::vector<std::string> Assembly::lost(const std::function<bool(const std::string&)>& is_lost) const {
  std::set<std::string> gone;
  for (bool more = true; more;) {
    more = false;
    for (const auto& s : support) {
      const auto ref = full(parts[s.part], s.need->ref());
      if (gone.contains(ref)) continue;
      const bool by_others = (s.met == Met::Given || s.met == Met::Named) && std::ranges::all_of(s.by, [&](const auto& x) { return gone.contains(full(parts[x.first], x.second->ref())); });
      if (by_others || is_lost(ref)) more = gone.insert(ref).second;
    }
    for (const auto& p : parts) {
      for (const auto* g : p.gives) {
        const auto ref = full(p, g->ref());
        if (gone.contains(ref)) continue;
        const auto rely = rely_of(p, *g);
        if (is_lost(ref) || (rely && !rely->holds([&](const ClaimRef& r) { return !gone.contains(full(p, r)); }))) more = gone.insert(ref).second;
      }
    }
  }
  std::vector<std::string> out;
  for (const auto& p : parts) {
    for (const auto* g : p.gives) {
      if (auto ref = full(p, g->ref()); gone.contains(ref)) out.push_back(std::move(ref));
    }
  }
  std::ranges::sort(out);
  return out;
}

}  // namespace kk::guarantees
