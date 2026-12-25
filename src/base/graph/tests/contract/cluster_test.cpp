// Leiden communities (docs/adr/0060).
#include <doctest/doctest.h>

#include <algorithm>
#include <set>

#include "kk/base/cluster.hpp"

using namespace kk;

namespace {

std::vector<base::WeightedEdge> clique(int from, int size) {
  std::vector<base::WeightedEdge> e;
  for (int i = from; i < from + size; ++i) {
    for (int j = i + 1; j < from + size; ++j) e.push_back({i, j, 1.0});
  }
  return e;
}

bool connected(int n, const std::vector<base::WeightedEdge>& edges, const std::vector<int>& c) {
  for (int label : std::set<int>(c.begin(), c.end())) {
    std::vector<int> members;
    for (int v = 0; v < n; ++v) {
      if (c[static_cast<std::size_t>(v)] == label) members.push_back(v);
    }
    std::set<int> seen{members.front()};
    std::vector<int> stack{members.front()};
    while (!stack.empty()) {
      int x = stack.back();
      stack.pop_back();
      for (const auto& e : edges) {
        for (auto [a, b] : {std::pair{e.a, e.b}, std::pair{e.b, e.a}}) {
          if (a == x && c[static_cast<std::size_t>(b)] == label && seen.insert(b).second) stack.push_back(b);
        }
      }
    }
    if (seen.size() != members.size()) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("cluster: two cliques joined by one edge are two communities") {
  auto e = clique(0, 5);
  auto b = clique(5, 5);
  e.insert(e.end(), b.begin(), b.end());
  e.push_back({4, 5, 1.0});
  auto c = base::leiden(10, e);
  CHECK(c == std::vector<int>{0, 0, 0, 0, 0, 1, 1, 1, 1, 1});
  CHECK(base::modularity(10, e, c) > 0.4);
}

TEST_CASE("cluster: a ring of triangles gives one community per triangle") {
  std::vector<base::WeightedEdge> e;
  for (int t = 0; t < 6; ++t) {
    auto tri = clique(3 * t, 3);
    e.insert(e.end(), tri.begin(), tri.end());
    e.push_back({3 * t + 2, (3 * t + 3) % 18, 1.0});
  }
  auto c = base::leiden(18, e);
  CHECK(std::set<int>(c.begin(), c.end()).size() == 6);
  for (int t = 0; t < 6; ++t) {
    CHECK(c[static_cast<std::size_t>(3 * t)] == c[static_cast<std::size_t>(3 * t + 1)]);
    CHECK(c[static_cast<std::size_t>(3 * t)] == c[static_cast<std::size_t>(3 * t + 2)]);
  }
}

TEST_CASE("cluster: no edges, bad edges and an empty graph") {
  CHECK(base::leiden(3, {}) == std::vector<int>{0, 1, 2});
  CHECK(base::leiden(2, {{0, 5, 1.0}, {0, 1, -1.0}}) == std::vector<int>{0, 1});
  CHECK(base::leiden(0, {}).empty());
}

TEST_CASE("cluster: random graphs give connected communities, the same twice, no worse than singletons") {
  unsigned seed = 11;
  auto rnd = [&] {
    seed = seed * 1103515245U + 12345U;
    return (seed >> 16) & 0x7fffU;
  };
  for (int round = 0; round < 100; ++round) {
    const int n = 4 + static_cast<int>(rnd() % 30);
    std::vector<base::WeightedEdge> e;
    for (int i = 0; i < n * 2; ++i) {
      e.push_back({static_cast<int>(rnd() % static_cast<unsigned>(n)), static_cast<int>(rnd() % static_cast<unsigned>(n)),
                   1.0 + static_cast<double>(rnd() % 3)});
    }
    auto c = base::leiden(n, e);
    REQUIRE(c.size() == static_cast<std::size_t>(n));
    CHECK(base::leiden(n, e) == c);
    CHECK(connected(n, e, c));
    std::vector<int> singletons(static_cast<std::size_t>(n));
    for (int v = 0; v < n; ++v) singletons[static_cast<std::size_t>(v)] = v;
    CHECK(base::modularity(n, e, c) >= base::modularity(n, e, singletons) - 1e-9);
  }
}

TEST_CASE("cluster: a higher resolution never gives fewer communities on two loose cliques") {
  auto e = clique(0, 4);
  auto b = clique(4, 4);
  e.insert(e.end(), b.begin(), b.end());
  e.push_back({3, 4, 1.0});
  auto low = base::leiden(8, e, 0.05);
  auto high = base::leiden(8, e, 1.0);
  CHECK(std::set<int>(low.begin(), low.end()).size() <= std::set<int>(high.begin(), high.end()).size());
}
