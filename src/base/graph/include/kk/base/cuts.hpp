#pragma once
// The cheapest way to part a weighted undirected graph in two (docs/adr/0095): where a block falls apart most easily, and
// what lies between two blocks.
#include <vector>

#include "kk/base/cluster.hpp"

namespace kk::base {

struct Cut {
  double weight = 0;      // of the edges that cross it
  std::vector<int> side;  // the nodes on one side, sorted
};

// The lightest set of edges that separates `t` from `s` (Edmonds, Karp); `side` holds s and what stays with it. Edges with an
// end outside 0..n-1 or a weight <= 0 are ignored, parallel edges add up. s == t or an end outside gives an empty cut.
Cut min_cut(int n, const std::vector<WeightedEdge>& edges, int s, int t);

// The lightest set of edges that parts the graph in two at all (Stoer, Wagner); `side` is the smaller side, with equal sides
// the one without node 0. Weight 0 when the graph is not connected, no side for fewer than two nodes.
// Takes n³ steps: for the functions of a block, not for a whole project.
Cut global_min_cut(int n, const std::vector<WeightedEdge>& edges);

}  // namespace kk::base
