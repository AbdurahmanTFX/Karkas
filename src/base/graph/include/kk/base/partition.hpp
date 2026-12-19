#pragma once
// How good a cut of items into clusters is, and how far two cuts are apart (docs/adr/0058): used to
// compare an automatic cut of a project into blocks (clustering of imports) with another cut.
#include <vector>

#include "kk/base/graph.hpp"

namespace kk::base {

// One cluster number per item (any integers; only equality matters).
using Partition = std::vector<int>;

// TurboMQ (Mitchell, Mancoridis): the sum over clusters of 2·inner / (2·inner + edges in or out of the
// cluster); 0 for a cluster without inner edges. g's nodes are the items.
double turbo_mq(const Digraph& g, const Partition& p);

// mno(A, B): the fewest moves of one item and joins of two clusters that turn A into B (optimal
// algorithm of Wen and Tzerpos). A and B must have the same size.
int mojo_moves(const Partition& a, const Partition& b);
// MoJo distance: the smaller of mno(A, B) and mno(B, A).
int mojo(const Partition& a, const Partition& b);
// The largest mno(A, reference) over every partition A of the same items.
int mojo_max(const Partition& reference);
// MoJoFM in percent: 100 · (1 − mno(A, reference) / mojo_max(reference)); 100 when mojo_max is 0.
double mojofm(const Partition& a, const Partition& reference);

// Adjusted Rand index (Hubert, Arabie): 1 for the same cut, about 0 for an unrelated one; 1 when both
// cuts are trivial and equal, 0 when trivial and different.
double adjusted_rand(const Partition& a, const Partition& b);

}  // namespace kk::base
