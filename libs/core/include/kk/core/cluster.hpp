#pragma once
// Communities of a weighted undirected graph by modularity (docs/adr/0060): the clustering of an import
// cuts a big folder into blocks whose modules use each other much and the rest little.
#include <vector>

namespace kk::core {

struct WeightedEdge {
  int a = 0;
  int b = 0;
  double w = 1.0;
};

// Leiden (Traag, Waltman, van Eck 2019): local moving, refinement inside each community, aggregation of the
// refined communities, repeated until nothing changes. Deterministic: nodes are visited in order, ties go to
// the community already held, then to the lowest number. Every community is connected (a final split into
// connected parts guards it). resolution > 1 gives more and smaller communities. Edges with an end outside
// 0..n-1 or a weight <= 0 are ignored; parallel edges add up. Returns one community number per node,
// numbered 0, 1, ... in order of their first node.
std::vector<int> leiden(int n, const std::vector<WeightedEdge>& edges, double resolution = 1.0);

// Modularity of `community` (one number per node) on that graph: sum over communities of
// inner weight / m − resolution · (strength / 2m)².
double modularity(int n, const std::vector<WeightedEdge>& edges, const std::vector<int>& community, double resolution = 1.0);

}  // namespace kk::core
