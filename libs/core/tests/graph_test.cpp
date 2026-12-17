// Graph algorithms and partition metrics (docs/adr/0058).
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <numeric>
#include <set>

#include "kk/core/graph.hpp"
#include "kk/core/partition.hpp"

using namespace kk::core;

namespace {

// Every node reachable from every other, as a matrix (paths of length >= 1).
std::vector<std::vector<char>> closure(const Digraph& g) {
  const auto n = static_cast<std::size_t>(g.size());
  std::vector<std::vector<char>> r(n, std::vector<char>(n, 0));
  for (std::size_t s = 0; s < n; ++s) {
    std::vector<int> stack(g.out[s].begin(), g.out[s].end());
    for (int v : stack) r[s][static_cast<std::size_t>(v)] = 1;
    while (!stack.empty()) {
      int x = stack.back();
      stack.pop_back();
      for (int y : g.out[static_cast<std::size_t>(x)]) {
        if (r[s][static_cast<std::size_t>(y)] == 0) {
          r[s][static_cast<std::size_t>(y)] = 1;
          stack.push_back(y);
        }
      }
    }
  }
  return r;
}

Digraph without(const Digraph& g, const std::vector<std::pair<int, int>>& drop) {
  std::vector<std::pair<int, int>> keep;
  for (int v = 0; v < g.size(); ++v) {
    for (int w : g.out[static_cast<std::size_t>(v)]) {
      if (std::find(drop.begin(), drop.end(), std::make_pair(v, w)) == drop.end()) keep.emplace_back(v, w);
    }
  }
  return make_digraph(g.size(), keep);
}

Partition canon(const Partition& p) {
  std::map<int, int> to;
  Partition out;
  for (int c : p) out.push_back(to.emplace(c, static_cast<int>(to.size())).first->second);
  return out;
}

// All partitions of n items as restricted growth strings.
std::vector<Partition> all_partitions(int n) {
  std::vector<Partition> out;
  Partition cur(static_cast<std::size_t>(n), 0);
  std::function<void(int, int)> rec = [&](int i, int max) {
    if (i == n) {
      out.push_back(cur);
      return;
    }
    for (int c = 0; c <= max + 1; ++c) {
      cur[static_cast<std::size_t>(i)] = c;
      rec(i + 1, std::max(max, c));
    }
  };
  if (n == 0) return {Partition{}};
  cur[0] = 0;
  rec(1, 0);
  return out;
}

// mno(A, B) for every A at once: from B, the inverse operations of move and join are move and split.
std::map<Partition, int> distances_to(const Partition& b) {
  std::map<Partition, int> dist{{canon(b), 0}};
  std::deque<Partition> queue{canon(b)};
  while (!queue.empty()) {
    auto p = queue.front();
    queue.pop_front();
    const int d = dist[p];
    const int k = *std::max_element(p.begin(), p.end()) + 1;
    std::vector<Partition> next;
    for (std::size_t x = 0; x < p.size(); ++x) {
      for (int c = 0; c <= k; ++c) {  // c == k: a new cluster
        if (c == p[x]) continue;
        auto q = p;
        q[x] = c;
        next.push_back(canon(q));
      }
    }
    for (int c = 0; c < k; ++c) {
      std::vector<std::size_t> members;
      for (std::size_t x = 0; x < p.size(); ++x) {
        if (p[x] == c) members.push_back(x);
      }
      const std::size_t m = members.size();
      for (std::size_t mask = 1; m >= 2 && mask + 1 < (std::size_t{1} << m); ++mask) {
        auto q = p;
        for (std::size_t i = 0; i < m; ++i) {
          if ((mask >> i) & 1U) q[members[i]] = k;
        }
        next.push_back(canon(q));
      }
    }
    for (auto& q : next) {
      if (dist.emplace(q, d + 1).second) queue.push_back(std::move(q));
    }
  }
  return dist;
}

}  // namespace

TEST_CASE("graph: an edge implied by a longer path is transitive") {
  // 0 -> 1 -> 2 and 0 -> 2
  auto g = make_digraph(3, {{0, 1}, {1, 2}, {0, 2}, {0, 0}, {5, 1}});
  CHECK(g.out[0] == std::vector<int>{1, 2});  // self loop and bad end dropped
  CHECK(transitive_edges(g) == std::vector<std::pair<int, int>>{{0, 2}});
}

TEST_CASE("graph: edges inside a cycle are never transitive and reachability is kept") {
  // 0 <-> 1, 0 -> 2, 1 -> 2, 2 -> 3, 0 -> 3
  auto g = make_digraph(4, {{0, 1}, {1, 0}, {0, 2}, {1, 2}, {2, 3}, {0, 3}});
  auto t = transitive_edges(g);
  CHECK(std::find(t.begin(), t.end(), std::make_pair(0, 1)) == t.end());
  CHECK(std::find(t.begin(), t.end(), std::make_pair(1, 0)) == t.end());
  CHECK(std::find(t.begin(), t.end(), std::make_pair(0, 3)) != t.end());
  CHECK(closure(without(g, t)) == closure(g));
}

TEST_CASE("graph: removing the transitive edges of random graphs keeps every reachability") {
  unsigned seed = 7;
  auto rnd = [&] {
    seed = seed * 1103515245U + 12345U;
    return (seed >> 16) & 0x7fffU;
  };
  for (int round = 0; round < 200; ++round) {
    const int n = 2 + static_cast<int>(rnd() % 7);
    std::vector<std::pair<int, int>> edges;
    for (int i = 0; i < n * 2; ++i) edges.emplace_back(static_cast<int>(rnd() % static_cast<unsigned>(n)), static_cast<int>(rnd() % static_cast<unsigned>(n)));
    auto g = make_digraph(n, edges);
    auto t = transitive_edges(g);
    CHECK(closure(without(g, t)) == closure(g));
  }
}

TEST_CASE("graph: immediate dominators of a diamond, a chain and an unreachable node") {
  // 0 -> {1, 2} -> 3, 3 -> 4; 5 unreachable
  auto g = make_digraph(6, {{0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 4}});
  auto idom = immediate_dominators(g, 0);
  CHECK(idom == std::vector<int>{0, 0, 0, 0, 3, -1});
  CHECK(immediate_dominators(g, 9) == std::vector<int>(6, -1));
}

TEST_CASE("graph: articulation points and bridges of the undirected view") {
  auto path = make_digraph(3, {{0, 1}, {2, 1}});
  auto c = cut_points(path);
  CHECK(c.articulation == std::vector<int>{1});
  CHECK(c.bridges == std::vector<std::pair<int, int>>{{0, 1}, {1, 2}});
  auto triangle = make_digraph(3, {{0, 1}, {1, 2}, {2, 0}});
  CHECK(cut_points(triangle).articulation.empty());
  CHECK(cut_points(triangle).bridges.empty());
  auto both_ways = make_digraph(2, {{0, 1}, {1, 0}});  // one undirected edge
  CHECK(cut_points(both_ways).bridges == std::vector<std::pair<int, int>>{{0, 1}});
}

TEST_CASE("graph: pagerank of a star puts the centre first and sums to 1") {
  auto g = make_digraph(4, {{1, 0}, {2, 0}, {3, 0}});
  auto r = pagerank(g);
  REQUIRE(r.size() == 4);
  CHECK(std::accumulate(r.begin(), r.end(), 0.0) == doctest::Approx(1.0));
  CHECK(r[0] > r[1]);
  CHECK(r[1] == doctest::Approx(r[2]));
  CHECK(pagerank(Digraph{}).empty());
}

TEST_CASE("partition: mojo of small known cases") {
  CHECK(mojo_moves({0, 0, 1}, {0, 1, 1}) == 1);        // move one item
  CHECK(mojo_moves({0, 0, 0}, {0, 1, 2}) == 2);        // two moves
  CHECK(mojo_moves({0, 1, 2}, {0, 0, 0}) == 2);        // two joins
  CHECK(mojo({0, 0, 0}, {0, 1, 2}) == 2);
  CHECK(mojo_moves({3, 3, 9}, {1, 1, 2}) == 0);        // labels do not matter
  CHECK(mojofm({0, 0, 1, 1}, {5, 5, 6, 6}) == doctest::Approx(100.0));
  CHECK(mojofm({0}, {0}) == doctest::Approx(100.0));
}

TEST_CASE("partition: mojo and its maximum agree with an exhaustive search on up to 6 items") {
  for (int n = 1; n <= 6; ++n) {
    const auto parts = all_partitions(n);
    for (const auto& b : parts) {
      const auto dist = distances_to(b);
      REQUIRE(dist.size() == parts.size());
      int worst = 0;
      for (const auto& a : parts) {
        const int d = dist.at(canon(a));
        worst = std::max(worst, d);
        CHECK(mojo_moves(a, b) == d);
      }
      CHECK(mojo_max(b) == worst);
    }
  }
}

TEST_CASE("partition: turbo mq and adjusted rand") {
  // two disconnected triangles
  auto g = make_digraph(6, {{0, 1}, {1, 2}, {2, 0}, {3, 4}, {4, 5}, {5, 3}});
  CHECK(turbo_mq(g, {0, 0, 0, 1, 1, 1}) == doctest::Approx(2.0));
  CHECK(turbo_mq(g, {0, 1, 2, 3, 4, 5}) == doctest::Approx(0.0));
  CHECK(adjusted_rand({0, 0, 1, 1}, {7, 7, 3, 3}) == doctest::Approx(1.0));
  CHECK(adjusted_rand({0, 0, 0}, {1, 1, 1}) == doctest::Approx(1.0));
  CHECK(adjusted_rand({0, 0, 1, 1}, {0, 1, 0, 1}) < 0.0);
}
