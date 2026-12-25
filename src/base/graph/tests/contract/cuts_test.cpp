#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <vector>

#include "kk/base/cuts.hpp"

using namespace kk::base;

namespace {

double across(const std::vector<WeightedEdge>& edges, const std::vector<int>& side) {
  double sum = 0;
  for (const auto& e : edges) {
    if (std::ranges::binary_search(side, e.a) != std::ranges::binary_search(side, e.b)) sum += e.w;
  }
  return sum;
}

}  // namespace

TEST_CASE("cuts: two groups held by one light edge") {
  const std::vector<WeightedEdge> e = {{0, 1, 3}, {1, 2, 3}, {0, 2, 3}, {3, 4, 3}, {4, 5, 3}, {3, 5, 3}, {2, 3, 1}};
  const auto all = global_min_cut(6, e);
  CHECK(all.weight == 1);
  CHECK(all.side == std::vector<int>{3, 4, 5});  // equal sides: the one without node 0
  const auto st = min_cut(6, e, 0, 5);
  CHECK(st.weight == 1);
  CHECK(st.side == std::vector<int>{0, 1, 2});
  CHECK(min_cut(6, e, 0, 1).weight == 6);
}

TEST_CASE("cuts: a graph in pieces, one node, wrong ends") {
  CHECK(global_min_cut(4, {{0, 1, 2}, {2, 3, 2}}).weight == 0);
  CHECK(min_cut(4, {{0, 1, 2}, {2, 3, 2}}, 0, 3).weight == 0);
  CHECK(global_min_cut(1, {}).side.empty());
  CHECK(min_cut(3, {{0, 1, 1}}, 1, 1).side.empty());
  CHECK(min_cut(3, {{0, 1, 1}, {1, 7, 5}, {1, 2, -3}}, 0, 9).side.empty());
  CHECK(min_cut(2, {{0, 1, 1}, {1, 0, 2}, {0, 0, 9}}, 0, 1).weight == 3);  // parallel edges add up
}

TEST_CASE("cuts: no cut of two hundred random graphs is lighter") {
  std::mt19937 r(7);
  for (int round = 0; round < 200; ++round) {
    const int n = 2 + static_cast<int>(r() % 8);
    std::vector<WeightedEdge> edges;
    for (int a = 0; a < n; ++a) {
      for (int b = a + 1; b < n; ++b) {
        if (r() % 100 < 55) edges.push_back({a, b, static_cast<double>(1 + r() % 5)});
      }
    }
    const int s = 0, t = n - 1;
    double best = 1e9, best_st = 1e9;
    for (unsigned mask = 1; mask + 1 < (1U << static_cast<unsigned>(n)); ++mask) {
      std::vector<int> side;
      for (int v = 0; v < n; ++v) {
        if ((mask >> static_cast<unsigned>(v) & 1U) != 0) side.push_back(v);
      }
      const double w = across(edges, side);
      best = std::min(best, w);
      if (side.front() == s && side.back() != t) best_st = std::min(best_st, w);
    }
    const auto all = global_min_cut(n, edges);
    CHECK(all.weight == doctest::Approx(best));
    CHECK(across(edges, all.side) == doctest::Approx(best));
    CHECK_FALSE(all.side.empty());
    CHECK(static_cast<int>(all.side.size()) * 2 <= n);
    const auto st = min_cut(n, edges, s, t);
    CHECK(st.weight == doctest::Approx(best_st));
    CHECK(across(edges, st.side) == doctest::Approx(best_st));
  }
}
