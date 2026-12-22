// Which part of a block each unit belongs to, and whether it changed.
#include "kk/guarantees/parts.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/graph.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

using analysis::Unit;
using analysis::UnitGraph;

namespace {

// "io.cpp" or "src/io.cpp" on a card means "blocks/io/src/io.cpp".
bool names_file(std::string_view name, std::string_view path) {
  return path == name || (path.size() > name.size() && path.ends_with(name) && path[path.size() - name.size() - 1] == '/');
}

// "ring.cpp:" where each file has a unit of this name.
std::string prefix_of(const Unit& u) { return u.name.substr(0, u.name.size() - u.plain().size()); }

// The classes around a unit, the inner one first.
std::vector<std::string> classes_of(const Unit& u) {
  std::vector<std::string> out;
  for (auto owner = std::string(u.owner()); !owner.empty();) {
    out.push_back(owner);
    const auto at = owner.rfind("::") != std::string::npos ? owner.rfind("::") : owner.rfind('.');
    owner = at == std::string::npos ? std::string() : owner.substr(0, at);
  }
  return out;
}

std::string stem_of(const Unit& u) { return u.at.empty() ? std::string() : std::filesystem::path(u.at.front().path).stem().string(); }

// Finds the part whose list means a unit: the unit itself, a class written beside it, its file, a class written elsewhere.
struct Lister {
  const UnitGraph& g;
  std::size_t first, last, none;
  std::map<std::string, std::size_t, std::less<>> named;  // a name on the card → its part
  std::set<std::string, std::less<>> meant;               // the names that mean something

  std::size_t by_name(const std::string& name) {
    const auto it = named.find(name);
    if (it == named.end()) return none;
    meant.insert(name);
    return it->second;
  }
  std::size_t part(std::size_t u) {
    const auto& unit = g.units[u];
    const auto prefix = prefix_of(unit);
    auto p = by_name(unit.name);
    if (!prefix.empty() && p == none) p = by_name(std::string(unit.plain()));
    std::size_t beside = none, elsewhere = none;
    if (unit.kind != "file") {
      for (const auto& c : classes_of(unit)) {
        for (const auto& name : prefix.empty() ? std::vector<std::string>{c} : std::vector<std::string>{prefix + c, c}) {
          const auto of = by_name(name);
          if (of == none) continue;
          auto& to = written_beside(name, unit) ? beside : elsewhere;
          if (to == none) to = of;
        }
      }
    }
    const auto file = by_file(unit);
    for (const auto x : {beside, file, elsewhere}) {
      if (p == none) p = x;
    }
    return p;
  }

 private:
  [[nodiscard]] bool written_beside(const std::string& type, const Unit& u) const {
    for (auto i = first; i < last; ++i) {
      if (g.units[i].name == type) return stem_of(g.units[i]) == stem_of(u);
    }
    return false;
  }
  std::size_t by_file(const Unit& u) {
    std::size_t out = none;
    for (std::size_t k = 0; k < u.at.size(); ++k) {
      for (const auto& [name, i] : named) {
        if (!names_file(name, u.at[k].path)) continue;
        meant.insert(name);
        if (k == 0 && out == none) out = i;  // where its body is
      }
    }
    return out;
  }
};

}  // namespace

const BlockParts::Part* BlockParts::find(std::string_view name) const {
  const auto it = std::ranges::find(parts, name, &Part::name);
  return it == parts.end() ? nullptr : &*it;
}

int BlockParts::part_of(std::size_t unit) const {
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (std::ranges::binary_search(parts[i].units, unit)) return static_cast<int>(i);
  }
  return -1;
}

BlockParts parts_of(const UnitGraph& g, const project::Block& b) {
  BlockParts out;
  out.block = b.id;
  const auto [first, last] = g.of(b.id);
  if (b.parts.empty()) {
    BlockParts::Part all;
    all.name = project::last_segment(b.id);
    for (auto u = first; u < last; ++u) {
      all.units.push_back(u);
      all.lines += g.units[u].lines;
    }
    out.parts.push_back(std::move(all));
    return out;
  }
  Lister list{g, first, last, b.parts.size(), {}, {}};
  std::size_t rest = b.parts.size();  // the part that names nothing
  for (std::size_t i = 0; i < b.parts.size(); ++i) {
    out.parts.push_back({b.parts[i].name, {}, 0, true});
    for (const auto& n : b.parts[i].units) list.named.emplace(n, i);
    if (b.parts[i].units.empty() && rest == b.parts.size()) rest = i;
  }
  std::vector<std::size_t> part(last - first, b.parts.size());
  std::vector<std::size_t> loose;
  for (auto u = first; u < last; ++u) {
    auto& p = part[u - first];
    p = list.part(u);
    if (p == b.parts.size()) p = rest;
    if (p == b.parts.size()) loose.push_back(u);
  }
  std::ranges::copy_if(loose, std::back_inserter(out.unlisted), [&](std::size_t u) { return g.units[u].kind != "file"; });
  for (const auto& p : b.parts) {
    for (const auto& n : p.units) {
      if (!list.meant.contains(n)) out.missing.push_back(n);
    }
  }
  // The rest by who it is tied to, a round after the other: the neighbours of neighbours come later.
  while (!loose.empty()) {
    std::map<std::size_t, std::map<std::size_t, int>> ties;  // unit → part → edges
    for (const auto u : loose) {  // what is left of a file goes with its functions
      if (g.units[u].kind != "file") continue;
      for (auto v = first; v < last; ++v) {
        if (part[v - first] != b.parts.size() && g.units[v].at.front().path == g.units[u].at.front().path) ties[u][part[v - first]] += g.units[v].lines + 1;
      }
    }
    for (const auto& e : g.edges) {
      if (e.from < first || e.from >= last || e.to < first || e.to >= last) continue;
      const auto a = part[e.from - first], c = part[e.to - first];
      if (a == b.parts.size() && c != b.parts.size()) ++ties[e.from][c];
      if (c == b.parts.size() && a != b.parts.size()) ++ties[e.to][a];
    }
    for (const auto u : loose) {
      const auto it = ties.find(u);
      std::size_t best = 0;  // tied to nothing: the first part of the card, in the last round
      if (it != ties.end()) best = std::ranges::max_element(it->second, {}, [](const auto& x) { return x.second; })->first;
      if (it != ties.end() || ties.empty()) part[u - first] = best;
    }
    std::erase_if(loose, [&](std::size_t u) { return part[u - first] != b.parts.size(); });
  }
  for (auto u = first; u < last; ++u) {
    auto& p = out.parts[part[u - first]];
    p.units.push_back(u);
    p.lines += g.units[u].lines;
  }
  return out;
}

std::string units_hash(const UnitGraph& g, const std::vector<std::size_t>& units) {
  std::vector<std::string> lines;
  for (const auto u : units) lines.push_back(g.units[u].name + " " + g.units[u].hash);
  std::ranges::sort(lines);
  return base::xxh3_hex(base::join(lines, "\n"));
}

std::vector<std::vector<std::size_t>> cut_circles(const UnitGraph& g, const BlockParts& p) {
  const auto [first, last] = g.of(p.block);
  std::vector<std::pair<int, int>> edges;
  for (const auto& e : g.edges) {
    if (e.from >= first && e.from < last && e.to >= first && e.to < last) edges.emplace_back(static_cast<int>(e.from - first), static_cast<int>(e.to - first));
  }
  std::vector<std::vector<std::size_t>> out;
  for (const auto& c : base::strong_components(base::make_digraph(static_cast<int>(last - first), edges))) {
    if (c.size() < 2) continue;
    std::vector<std::size_t> units;
    std::set<int> parts;
    for (const int v : c) {
      units.push_back(first + static_cast<std::size_t>(v));
      parts.insert(p.part_of(units.back()));
    }
    if (parts.size() > 1) out.push_back(std::move(units));
  }
  return out;
}

}  // namespace kk::guarantees
