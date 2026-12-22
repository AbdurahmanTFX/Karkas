// A block falls into parts: by its files, a large file by who is tied to whom.
#include <fmt/format.h>
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/cluster.hpp"
#include "kk/base/cuts.hpp"
#include "kk/base/graph.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

namespace fs = std::filesystem;

using analysis::UnitGraph;

namespace {

struct Cluster {
  std::vector<std::size_t> units;  // sorted
  int lines = 0;
};

struct Divider {
  const UnitGraph& g;
  PartLimits limits;
  std::vector<base::WeightedEdge> ties;  // between units, by their numbers in the graph

  Divider(const UnitGraph& graph, const std::vector<std::size_t>& units, const PartLimits& l) : g(graph), limits(l) {
    const std::set<std::size_t> inside(units.begin(), units.end());
    for (const auto& e : g.edges) {
      if (inside.contains(e.from) && inside.contains(e.to)) ties.push_back({static_cast<int>(e.from), static_cast<int>(e.to), e.call ? 1.0 : 0.5});
    }
    // A class and its methods belong together more than any call says.
    for (const auto u : units) {
      const auto owner = g.units[u].owner();
      if (owner.empty()) continue;
      for (const auto t : units) {
        if (g.units[t].kind == "type" && g.units[t].plain() == owner && g.units[t].at.front().path == g.units[u].at.front().path) ties.push_back({static_cast<int>(u), static_cast<int>(t), 1.0});
      }
    }
  }

  [[nodiscard]] Cluster cluster(std::vector<std::size_t> units) const {
    Cluster c;
    std::ranges::sort(units);
    for (const auto u : units) c.lines += g.units[u].lines;
    c.units = std::move(units);
    return c;
  }

  // Units that call each other in a circle, as one node each.
  [[nodiscard]] std::vector<Cluster> atoms(const std::vector<std::size_t>& units) const {
    std::map<std::size_t, int> at;
    for (const auto u : units) at.emplace(u, static_cast<int>(at.size()));
    std::vector<std::pair<int, int>> edges;
    for (const auto& e : g.edges) {
      if (at.contains(e.from) && at.contains(e.to)) edges.emplace_back(at[e.from], at[e.to]);
    }
    std::vector<Cluster> out;
    for (const auto& c : base::strong_components(base::make_digraph(static_cast<int>(units.size()), edges))) {
      std::vector<std::size_t> of;
      for (const int v : c) of.push_back(units[static_cast<std::size_t>(v)]);
      out.push_back(cluster(std::move(of)));
    }
    return out;
  }

  // The ties between some clusters, by their places in the list.
  [[nodiscard]] std::vector<base::WeightedEdge> between(const std::vector<Cluster>& nodes) const {
    std::map<int, int> at;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      for (const auto u : nodes[i].units) at[static_cast<int>(u)] = static_cast<int>(i);
    }
    std::map<std::pair<int, int>, double> sum;
    for (const auto& e : ties) {
      const auto a = at.find(e.a), b = at.find(e.b);
      if (a == at.end() || b == at.end() || a->second == b->second) continue;
      sum[std::minmax(a->second, b->second)] += e.w;
    }
    std::vector<base::WeightedEdge> out;
    for (const auto& [ab, w] : sum) out.push_back({ab.first, ab.second, w});
    return out;
  }

  [[nodiscard]] Cluster join(const std::vector<Cluster>& nodes, const std::vector<std::size_t>& of) const {
    std::vector<std::size_t> units;
    for (const auto i : of) units.insert(units.end(), nodes[i].units.begin(), nodes[i].units.end());
    return cluster(std::move(units));
  }

  // Cuts the nodes until every piece fits a part or is one node.
  void cut(const std::vector<Cluster>& nodes, std::vector<Cluster>& out) const {
    const int lines = std::accumulate(nodes.begin(), nodes.end(), 0, [](int n, const Cluster& c) { return n + c.lines; });
    if (lines <= limits.large || nodes.size() == 1) {
      std::vector<std::size_t> all(nodes.size());
      std::iota(all.begin(), all.end(), std::size_t{0});
      out.push_back(join(nodes, all));
      return;
    }
    const auto edges = between(nodes);
    const int n = static_cast<int>(nodes.size());
    std::vector<std::vector<std::size_t>> pieces;
    for (const double resolution : {1.0, 2.0, 4.0, 8.0}) {
      const auto community = base::leiden(n, edges, resolution);
      std::map<int, std::vector<std::size_t>> by;
      for (std::size_t i = 0; i < nodes.size(); ++i) by[community[i]].push_back(i);
      if (by.size() < 2) continue;
      for (auto& [_, of] : by) pieces.push_back(std::move(of));
      break;
    }
    if (pieces.empty()) {  // one tight knot: where the fewest calls cross
      const auto c = base::global_min_cut(n, edges);
      pieces.resize(2);
      for (std::size_t i = 0; i < nodes.size(); ++i) pieces[std::ranges::binary_search(c.side, static_cast<int>(i)) ? 1 : 0].push_back(i);
    }
    for (const auto& of : pieces) {
      std::vector<Cluster> inner;
      for (const auto i : of) inner.push_back(nodes[i]);
      cut(inner, out);
    }
  }

  // Joins what is too small with what it is tied to most, as long as the two fit one part.
  void pack(std::vector<Cluster>& all, const std::function<std::string(const Cluster&)>& home) const {
    while (all.size() > 1) {
      const auto edges = between(all);
      std::size_t small = all.size();
      std::size_t partner = all.size();
      std::vector<std::size_t> order(all.size());
      std::iota(order.begin(), order.end(), std::size_t{0});
      std::ranges::stable_sort(order, {}, [&](std::size_t i) { return all[i].lines; });
      for (const auto i : order) {
        if (all[i].lines >= limits.small) break;
        double best = 0;
        for (const auto& e : edges) {
          const auto a = static_cast<std::size_t>(e.a), b = static_cast<std::size_t>(e.b);
          if (a != i && b != i) continue;
          const auto other = a == i ? b : a;
          if (all[other].lines + all[i].lines > limits.large) continue;
          if (e.w > best || (e.w == best && partner != all.size() && other < partner)) best = e.w, partner = other;
        }
        if (partner == all.size()) {  // tied to nobody: the smallest of its file, then the smallest of all
          for (const bool same_file : {true, false}) {
            for (const auto k : order) {
              if (k == i || all[k].lines + all[i].lines > limits.large || (same_file && home(all[k]) != home(all[i]))) continue;
              partner = k;
              break;
            }
            if (partner != all.size()) break;
          }
        }
        if (partner != all.size()) {
          small = i;
          break;
        }
      }
      if (small == all.size()) return;
      auto units = all[partner].units;
      units.insert(units.end(), all[small].units.begin(), all[small].units.end());
      all[partner] = cluster(std::move(units));
      all.erase(all.begin() + static_cast<std::ptrdiff_t>(small));
    }
  }
};

// Names for clusters, and the shortest lists of names that say what is in them.
struct Namer {
  const UnitGraph& g;
  std::map<std::string, std::string> file_name;  // path → as short as it is clear
  std::map<std::string, std::string> stem;       // path → "parse" of parse.cpp and parse.hpp
  std::string prefix;                            // "ZSTD_" where most names of the block begin with it

  Namer(const UnitGraph& graph, const std::vector<std::size_t>& units) : g(graph) {
    std::set<std::string> paths;
    for (const auto u : units) {
      for (const auto& s : g.units[u].at) paths.insert(s.path);
    }
    for (const auto& p : paths) {
      auto name = fs::path(p).filename().string();
      auto left = fs::path(p).parent_path();
      auto shared = [&] { return std::ranges::any_of(paths, [&](const std::string& q) { return q != p && (q == name || q.ends_with("/" + name)); }); };
      while (shared() && !left.empty() && left != left.root_path()) {
        name = left.filename().string() + "/" + name;
        left = left.parent_path();
      }
      file_name[p] = name;
      stem[p] = fs::path(p).stem().string();
    }
    std::map<std::string, std::size_t> begins;
    std::size_t functions = 0;
    for (const auto u : units) {
      if (g.units[u].kind != "function") continue;
      ++functions;
      const auto at = g.units[u].plain().find('_');
      if (at != std::string_view::npos && at > 0) ++begins[std::string(g.units[u].plain().substr(0, at + 1))];
    }
    for (const auto& [begin, n] : begins) {
      if (functions >= 8 && n * 2 > functions) prefix = begin;
    }
  }
  [[nodiscard]] const std::string& path(std::size_t u) const { return g.units[u].at.front().path; }
  [[nodiscard]] const std::string& stem_of(std::size_t u) const { return stem.at(path(u)); }
  // The stem most lines of a cluster stand in.
  [[nodiscard]] std::string home(const Cluster& c) const {
    std::map<std::string, int> lines;
    for (const auto u : c.units) lines[stem_of(u)] += g.units[u].lines + 1;
    return lines.empty() ? std::string() : std::ranges::max_element(lines, {}, [](const auto& x) { return x.second; })->first;
  }
  // A name nobody has: of the unit the outside uses most, then of the longest; a number only when they are all taken.
  [[nodiscard]] std::string head(const Cluster& c, std::set<std::string>& taken) const {
    std::map<std::size_t, int> in;
    for (const auto& e : g.edges) {
      if (std::ranges::binary_search(c.units, e.to) && !std::ranges::binary_search(c.units, e.from)) ++in[e.to];
    }
    auto order = c.units;
    std::ranges::stable_sort(order, std::ranges::greater{}, [&](std::size_t u) {
      const auto& x = g.units[u];
      const bool says_something = (x.kind == "function" || x.kind == "type") && x.lines > 1;
      return std::tuple(says_something, in[u], x.lines);
    });
    std::string first;
    for (const auto u : order) {
      auto plain = g.units[u].plain();
      if (!prefix.empty() && plain.size() > prefix.size() + 2 && plain.starts_with(prefix)) plain.remove_prefix(prefix.size());
      const auto at = plain.find_last_of(":.");
      const auto name = base::to_ident(std::string(at == std::string_view::npos ? plain : plain.substr(at + 1)));
      if (name.empty()) continue;
      if (taken.insert(name).second) return name;
      if (first.empty()) first = name;
    }
    if (first.empty()) first = "part";
    auto name = first;
    for (int n = 2; !taken.insert(name).second; ++n) name = first + "_" + std::to_string(n);
    return name;
  }
};

// Clusters as lines of a card. A file that lies in one cluster, but for a function or two, is listed as a file; where a file is
// divided every cluster names its units, a class for all its methods, so that a new function goes to the part it is tied to.
std::vector<project::PartDecl> lines_of(const UnitGraph& g, const std::vector<Cluster>& clusters, const Namer& names, std::set<std::string> taken) {
  constexpr double kNearlyAll = 0.8;
  std::map<std::string, std::map<std::size_t, int>> share;  // stem → clusters → lines
  for (std::size_t i = 0; i < clusters.size(); ++i) {
    for (const auto u : clusters[i].units) share[names.stem_of(u)][i] += g.units[u].lines + 1;
  }
  std::map<std::string, std::size_t> lister;  // stem → the cluster that lists it
  for (const auto& [stem, by] : share) {
    const auto most = std::ranges::max_element(by, {}, [](const auto& x) { return x.second; });
    const int all = std::accumulate(by.begin(), by.end(), 0, [](int n, const auto& x) { return n + x.second; });
    if (by.size() == 1 || most->second >= kNearlyAll * all) lister[stem] = most->first;
  }
  auto lists = [&](std::size_t cluster, const std::string& stem) {
    const auto it = lister.find(stem);
    return it != lister.end() && it->second == cluster;
  };
  // First those named by a file of their own, so that no function takes the name of a file.
  std::vector<std::string> part_names(clusters.size());
  for (const bool by_file : {true, false}) {
    for (std::size_t i = 0; i < clusters.size(); ++i) {
      const auto home = names.home(clusters[i]);
      const auto ident = base::to_ident(home);
      if ((lists(i, home) && !ident.empty() && !taken.contains(ident)) == by_file && part_names[i].empty()) {
        part_names[i] = by_file ? ident : names.head(clusters[i], taken);
        taken.insert(part_names[i]);
      }
    }
  }
  std::vector<project::PartDecl> out;
  for (std::size_t i = 0; i < clusters.size(); ++i) {
    const auto& c = clusters[i];
    project::PartDecl p;
    std::set<std::string> files;
    std::vector<std::string> units;
    for (const auto u : c.units) {
      if (lists(i, names.stem_of(u))) {
        for (const auto& s : g.units[u].at) {
          if (names.stem.at(s.path) == names.stem_of(u)) files.insert(names.file_name.at(s.path));
        }
        continue;
      }
      if (g.units[u].kind == "file") continue;  // goes with its functions
      const auto owner = g.units[u].owner();
      const auto prefix = g.units[u].name.substr(0, g.units[u].name.size() - g.units[u].plain().size());
      // Its class says where it goes only when the card names the class itself, not just the file the class is written in.
      const bool with_class = !owner.empty() && std::ranges::any_of(c.units, [&](std::size_t t) { return g.units[t].name == prefix + std::string(owner) && !lists(i, names.stem_of(t)); });
      if (!with_class) units.push_back(g.units[u].name);
    }
    p.name = part_names[i];
    p.units.assign(files.begin(), files.end());
    p.units.insert(p.units.end(), units.begin(), units.end());
    out.push_back(std::move(p));
  }
  return out;
}

std::string too_long(const UnitGraph& g, const std::string& name, const Cluster& c, const PartLimits& l) {
  if (c.units.size() == 1) return fmt::format("{}: {} is one function of {} lines, more than a part should have ({})", name, g.units[c.units.front()].name, c.lines, l.large);
  return fmt::format("{}: {} lines in functions that call each other in a circle, more than a part should have ({})", name, c.lines, l.large);
}

// In the order of the files, then of the lines.
void in_order(const UnitGraph& g, const Namer& names, std::vector<Cluster>& clusters) {
  std::ranges::stable_sort(clusters, {}, [&](const Cluster& c) {
    const auto home = names.home(c);
    int line = 1 << 30;
    for (const auto u : c.units) {
      if (names.stem_of(u) == home) line = std::min(line, g.units[u].at.front().from);
    }
    return std::pair(home, line);
  });
}

}  // namespace

Division divide(const UnitGraph& g, std::string_view block, const PartLimits& limits) {
  Division out;
  const auto [first, last] = g.of(block);
  std::vector<std::size_t> units(last - first);
  std::iota(units.begin(), units.end(), first);
  int lines = 0;
  for (const auto u : units) lines += g.units[u].lines;
  if (lines <= limits.large) {
    project::PartDecl all;
    all.name = project::last_segment(block);
    out.parts.push_back(std::move(all));
    return out;
  }
  const Divider d(g, units, limits);
  const Namer names(g, units);
  std::map<std::string, std::vector<std::size_t>> files;
  for (const auto u : units) files[names.stem_of(u)].push_back(u);
  std::vector<Cluster> all;
  // Functions of several files that call each other in a circle are one piece; the files keep the rest.
  for (const auto& atom : d.atoms(units)) {
    if (std::ranges::all_of(atom.units, [&](std::size_t u) { return names.stem_of(u) == names.stem_of(atom.units.front()); })) continue;
    for (const auto u : atom.units) std::erase(files[names.stem_of(u)], u);
    all.push_back(atom);
  }
  std::erase_if(files, [](const auto& f) { return f.second.empty(); });
  for (const auto& [_, of] : files) {
    if (d.cluster(of).lines <= limits.large) all.push_back(d.cluster(of));
    else d.cut(d.atoms(of), all);
  }
  d.pack(all, [&](const Cluster& c) { return names.home(c); });
  in_order(g, names, all);
  out.parts = lines_of(g, all, names, {});
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (all[i].lines > limits.large) out.notes.push_back(too_long(g, out.parts[i].name, all[i], limits));
  }
  return out;
}

Division keep(const UnitGraph& g, const project::Block& b, bool split, const PartLimits& limits) {
  if (b.parts.empty()) return divide(g, b.id, limits);
  Division out;
  const auto now = parts_of(g, b);
  const auto [first, last] = g.of(b.id);
  std::vector<std::size_t> units(last - first);
  std::iota(units.begin(), units.end(), first);
  const Divider d(g, units, limits);
  const Namer names(g, units);
  std::set<std::string> taken;
  for (const auto& p : b.parts) taken.insert(p.name);
  for (std::size_t i = 0; i < b.parts.size(); ++i) {
    auto p = b.parts[i];
    const auto& has = now.parts[i];
    const bool named = !p.units.empty();
    if (has.units.empty()) {
      const auto gives = std::ranges::count(b.gives, p.name, &project::Give::part);
      out.notes.push_back(fmt::format("{}: nothing of it is left in the code{}", p.name, gives == 0 ? "" : fmt::format(", its {} guarantees go", gives)));
      continue;
    }
    std::erase_if(p.units, [&](const std::string& n) { return std::ranges::find(now.missing, n) != now.missing.end(); });
    if (named) {  // what was placed by its ties is written down, so that it stays when the ties change
      for (const auto u : has.units) {
        if (std::ranges::find(now.unlisted, u) != now.unlisted.end()) p.units.push_back(g.units[u].name);
      }
    }
    if (has.lines <= limits.large) {
      out.parts.push_back(std::move(p));
      continue;
    }
    std::vector<Cluster> pieces;
    d.cut(d.atoms(has.units), pieces);
    d.pack(pieces, [&](const Cluster& c) { return names.home(c); });
    if (pieces.size() < 2) {
      out.notes.push_back(too_long(g, p.name, pieces.front(), limits));
      out.parts.push_back(std::move(p));
      continue;
    }
    if (!split) {
      out.notes.push_back(fmt::format("{}: {} lines, more than a part should have ({}), it falls into {}", p.name, has.lines, limits.large, pieces.size()));
      out.parts.push_back(std::move(p));
      continue;
    }
    // The piece with most of what the guarantees speak of, else with most of the lines, keeps the name and the list; the
    // others say what they took out of it.
    in_order(g, names, pieces);
    std::set<std::string_view> evidence;
    for (const auto& x : b.gives) {
      if (x.part == p.name) evidence.insert(x.evidence.begin(), x.evidence.end());
    }
    const auto main = std::ranges::max_element(pieces, {}, [&](const Cluster& c) {
      return std::pair(std::ranges::count_if(c.units, [&](std::size_t u) { return evidence.contains(g.units[u].name) || evidence.contains(g.units[u].plain()); }), c.lines);
    }) - pieces.begin();
    std::vector<project::PartDecl> fresh;
    for (std::size_t k = 0; k < pieces.size(); ++k) {
      if (static_cast<std::ptrdiff_t>(k) == main) continue;
      project::PartDecl x;
      x.name = names.head(pieces[k], taken);
      for (const auto u : pieces[k].units) x.units.push_back(g.units[u].name);
      std::erase_if(p.units, [&](const std::string& n) { return std::ranges::find(x.units, n) != x.units.end(); });
      if (pieces[k].lines > limits.large) out.notes.push_back(too_long(g, x.name, pieces[k], limits));
      fresh.push_back(std::move(x));
    }
    if (p.units.empty() && named) {
      for (const auto u : pieces[static_cast<std::size_t>(main)].units) p.units.push_back(g.units[u].name);
    }
    out.parts.push_back(std::move(p));
    out.parts.insert(out.parts.end(), std::make_move_iterator(fresh.begin()), std::make_move_iterator(fresh.end()));
  }
  if (out.parts.empty()) {  // everything on the card is gone
    auto anew = divide(g, b.id, limits);
    out.parts = std::move(anew.parts);
    out.notes.insert(out.notes.end(), anew.notes.begin(), anew.notes.end());
  }
  return out;
}

}  // namespace kk::guarantees
