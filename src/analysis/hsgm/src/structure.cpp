#include "kk/hsgm/structure.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>

#include "graph.hpp"
#include "kk/base/graph.hpp"
#include "kk/hsgm/input.hpp"
#include "text.hpp"

namespace kk::hsgm {

namespace {

base::Digraph digraph_of(const detail::Graph& g) { return base::Digraph{g.out}; }

}  // namespace

Structure structure(const Input& in) {
  Structure s;
  const auto drawn = detail::drawn_graph(in);
  const auto deps = detail::dependency_graph(in);  // i -> j: i depends on j
  s.blocks = static_cast<int>(drawn.nodes.size());
  for (const auto& out : drawn.out) s.links += static_cast<int>(out.size());

  // Transitive links of the drawn graph, each with one block in between.
  const auto dg = digraph_of(drawn);
  const auto reach = detail::reach(drawn, false);
  for (const auto& [a, c] : base::transitive_edges(dg)) {
    std::string via;
    for (int b : drawn.out[static_cast<std::size_t>(a)]) {
      if (b != c && reach[static_cast<std::size_t>(b)][static_cast<std::size_t>(c)] != 0) {
        via = drawn.nodes[static_cast<std::size_t>(b)];
        break;
      }
    }
    s.transitive.push_back({drawn.nodes[static_cast<std::size_t>(a)], drawn.nodes[static_cast<std::size_t>(c)], via});
  }

  // Dominators of the dependency graph from the entry block.
  for (const auto& b : in.snap.blocks) {
    if (b.kind == "entry") {
      s.entry = b.id;
      break;
    }
  }
  if (auto it = deps.at.find(s.entry); it != deps.at.end()) {
    const int root = it->second;
    const auto idom = base::immediate_dominators(digraph_of(deps), root);
    std::map<int, std::vector<std::string>> under;  // dominator → every node below it in the dominator tree
    for (int v = 0; v < static_cast<int>(idom.size()); ++v) {
      if (idom[static_cast<std::size_t>(v)] == -1 || v == root) continue;
      for (int d = idom[static_cast<std::size_t>(v)]; d != root && d != -1; d = idom[static_cast<std::size_t>(d)]) {
        under[d].push_back(deps.nodes[static_cast<std::size_t>(v)]);
      }
    }
    for (auto& [d, list] : under) {
      std::sort(list.begin(), list.end());
      s.dominators.emplace_back(deps.nodes[static_cast<std::size_t>(d)], std::move(list));
    }
    std::stable_sort(s.dominators.begin(), s.dominators.end(),
                     [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });
  }

  // Cut points of the whole code schema (every link kind, either direction).
  const auto cuts = base::cut_points(digraph_of(deps));
  for (int v : cuts.articulation) s.articulation.push_back(deps.nodes[static_cast<std::size_t>(v)]);
  for (const auto& [a, b] : cuts.bridges) s.bridges.emplace_back(deps.nodes[static_cast<std::size_t>(a)], deps.nodes[static_cast<std::size_t>(b)]);

  // Rank: who is depended upon most.
  const auto pr = base::pagerank(digraph_of(deps));
  std::vector<std::pair<std::string, double>> all;
  for (std::size_t i = 0; i < pr.size(); ++i) all.emplace_back(deps.nodes[i], pr[i]);
  std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  if (all.size() > 10) all.resize(10);
  s.rank = std::move(all);
  return s;
}

std::string to_text(const Structure& s) {
  std::string out = fmt::format("@hsgm structure blocks={} links={}\n", s.blocks, s.links);
  if (s.blocks == 0) return out + "no code blocks\n";
  out += fmt::format("--- transitive links ({} of {}: a longer path already says it)\n", s.transitive.size(), s.links);
  std::vector<std::vector<std::string>> rows;
  for (const auto& t : s.transitive) rows.push_back({t.from + " -> " + t.to, "via " + t.via});
  if (rows.size() > detail::kListCap) {
    auto more = rows.size() - detail::kListCap;
    rows.resize(detail::kListCap);
    rows.push_back({fmt::format("… ({} more)", more)});
  }
  out += rows.empty() ? "none\n" : detail::table(rows);
  if (s.entry.empty()) {
    out += "--- dominators: no entry block\n";
  } else {
    out += fmt::format("--- dominators from {} (every dependency path to the blocks on the right goes through the left)\n", s.entry);
    rows.clear();
    for (const auto& [d, list] : s.dominators) rows.push_back({d, detail::capped(list, ", ")});
    out += rows.empty() ? "none\n" : detail::table(rows);
  }
  out += "--- cut points (removing one splits the schema)\n";
  std::vector<std::string> bridges;
  for (const auto& [a, b] : s.bridges) bridges.push_back(a + " -- " + b);
  out += "blocks  " + (s.articulation.empty() ? std::string("none") : detail::capped(s.articulation, ", ")) + "\n";
  out += "links   " + (bridges.empty() ? std::string("none") : detail::capped(bridges, ", ")) + "\n";
  out += "--- rank (depended upon most)\n";
  rows.clear();
  for (const auto& [id, r] : s.rank) rows.push_back({id, fmt::format("{:.3f}", r)});
  out += detail::table(rows);
  out += "assume transitive links use the links as drawn (data, event, call, state); the rest uses dependencies as propagation does\n";
  out += "assume dominators start at the entry block; cut points ignore direction; rank flows from a block to what it depends on\n";
  return out;
}

}  // namespace kk::hsgm
