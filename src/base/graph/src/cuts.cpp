#include "kk/base/cuts.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

#include "kk/base/cluster.hpp"

namespace kk::base {

namespace {

constexpr double kNothing = 1e-12;

bool usable(const WeightedEdge& e, int n) { return e.a >= 0 && e.b >= 0 && e.a < n && e.b < n && e.a != e.b && e.w > 0; }

}  // namespace

Cut min_cut(int n, const std::vector<WeightedEdge>& edges, int s, int t) {
  if (s < 0 || t < 0 || s >= n || t >= n || s == t) return {};
  struct Arc {
    int to;
    double left;  // what may still flow
  };
  std::vector<Arc> arcs;  // an arc and the one back stand side by side
  std::vector<std::vector<std::size_t>> out(static_cast<std::size_t>(n));
  for (const auto& e : edges) {
    if (!usable(e, n)) continue;
    out[static_cast<std::size_t>(e.a)].push_back(arcs.size());
    arcs.push_back({e.b, e.w});
    out[static_cast<std::size_t>(e.b)].push_back(arcs.size());
    arcs.push_back({e.a, e.w});
  }
  constexpr auto kNone = std::numeric_limits<std::size_t>::max();
  Cut cut;
  std::vector<std::size_t> came(static_cast<std::size_t>(n));
  std::vector<bool> seen;
  while (true) {
    seen.assign(static_cast<std::size_t>(n), false);
    std::ranges::fill(came, kNone);
    std::deque<int> open{s};
    seen[static_cast<std::size_t>(s)] = true;
    while (!open.empty() && !seen[static_cast<std::size_t>(t)]) {
      const int v = open.front();
      open.pop_front();
      for (const auto a : out[static_cast<std::size_t>(v)]) {
        const auto to = static_cast<std::size_t>(arcs[a].to);
        if (seen[to] || arcs[a].left <= kNothing) continue;
        seen[to] = true;
        came[to] = a;
        open.push_back(arcs[a].to);
      }
    }
    if (!seen[static_cast<std::size_t>(t)]) break;
    double flow = std::numeric_limits<double>::max();
    for (int v = t; v != s; v = arcs[came[static_cast<std::size_t>(v)] ^ 1U].to) flow = std::min(flow, arcs[came[static_cast<std::size_t>(v)]].left);
    for (int v = t; v != s; v = arcs[came[static_cast<std::size_t>(v)] ^ 1U].to) {
      arcs[came[static_cast<std::size_t>(v)]].left -= flow;
      arcs[came[static_cast<std::size_t>(v)] ^ 1U].left += flow;
    }
    cut.weight += flow;
  }
  for (int v = 0; v < n; ++v) {
    if (seen[static_cast<std::size_t>(v)]) cut.side.push_back(v);
  }
  return cut;
}

Cut global_min_cut(int n, const std::vector<WeightedEdge>& edges) {
  if (n < 2) return {};
  const auto size = static_cast<std::size_t>(n);
  std::vector<double> w(size * size);
  for (const auto& e : edges) {
    if (!usable(e, n)) continue;
    w[static_cast<std::size_t>(e.a) * size + static_cast<std::size_t>(e.b)] += e.w;
    w[static_cast<std::size_t>(e.b) * size + static_cast<std::size_t>(e.a)] += e.w;
  }
  std::vector<std::vector<int>> merged(size);  // the nodes each one stands for
  for (std::size_t i = 0; i < size; ++i) merged[i] = {static_cast<int>(i)};
  std::vector<std::size_t> alive(size);
  std::iota(alive.begin(), alive.end(), std::size_t{0});
  Cut best;
  best.weight = std::numeric_limits<double>::max();
  while (alive.size() > 1) {
    // Add the node that is tied most to the ones added so far; the last one is cut off from all the others.
    std::vector<double> tie(size);
    std::vector<bool> added(size);
    std::size_t before = alive.front(), last = alive.front();
    for (std::size_t k = 0; k < alive.size(); ++k) {
      std::size_t next = size;
      for (const auto v : alive) {
        if (!added[v] && (next == size || tie[v] > tie[next] + kNothing)) next = v;
      }
      added[next] = true;
      before = last;
      last = next;
      for (const auto v : alive) {
        if (!added[v]) tie[v] += w[next * size + v];
      }
    }
    if (tie[last] < best.weight - kNothing) {
      best.weight = tie[last];
      best.side = merged[last];
    }
    merged[before].insert(merged[before].end(), merged[last].begin(), merged[last].end());
    for (const auto v : alive) {
      if (v == before || v == last) continue;
      w[before * size + v] += w[last * size + v];
      w[v * size + before] = w[before * size + v];
    }
    std::erase(alive, last);
  }
  std::ranges::sort(best.side);
  const bool with_first = !best.side.empty() && best.side.front() == 0;
  if (best.side.size() * 2 > size || (best.side.size() * 2 == size && with_first)) {
    std::vector<int> other;
    for (int v = 0; v < n; ++v) {
      if (!std::ranges::binary_search(best.side, v)) other.push_back(v);
    }
    best.side = std::move(other);
  }
  return best;
}

}  // namespace kk::base
