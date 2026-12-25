#pragma once
// Graph algorithms over the schema (docs/adr/0058): implied (transitive) edges, dominators, cut points
// and rank. Pure and deterministic; nodes are 0..n-1, the caller keeps the names.
#include <utility>
#include <vector>

namespace kk::base {

// Adjacency lists: out[v] sorted, without duplicates and without self loops.
struct Digraph {
  std::vector<std::vector<int>> out;
  [[nodiscard]] int size() const { return static_cast<int>(out.size()); }
};

// A graph of n nodes; edges with an end outside 0..n-1 and self loops are dropped, duplicates merged.
Digraph make_digraph(int n, const std::vector<std::pair<int, int>>& edges);

// Strongly connected components (Tarjan, iterative): members sorted, components sorted by first member.
std::vector<std::vector<int>> strong_components(const Digraph& g);

// The edges a longer path already implies (a->c when a->b->...->c exists), sorted. Computed on the
// condensation: an edge inside a strongly connected component is never reported, an edge between two
// components is reported when the components' edge is implied. Removing every reported edge keeps
// every reachability.
std::vector<std::pair<int, int>> transitive_edges(const Digraph& g);

// Immediate dominators from `root` (Cooper, Harvey, Kennedy): idom[root] = root, -1 for a node the
// root does not reach (and for every node when root is out of range).
std::vector<int> immediate_dominators(const Digraph& g, int root);

// Articulation points and bridges of the undirected view of the graph (an edge in either direction
// joins two nodes). Sorted; a bridge is (min, max).
struct CutPoints {
  std::vector<int> articulation;
  std::vector<std::pair<int, int>> bridges;
};
CutPoints cut_points(const Digraph& g);

// PageRank by power iteration: rank flows along the edges; the rank of a node without out edges is
// spread evenly. Sums to 1 (empty for an empty graph).
std::vector<double> pagerank(const Digraph& g, double damping = 0.85, int max_rounds = 100, double tolerance = 1e-10);

}  // namespace kk::base
