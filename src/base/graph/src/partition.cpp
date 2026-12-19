// Partition metrics (docs/adr/0058).
#include "kk/base/partition.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>

#include "kk/base/graph.hpp"

namespace kk::base {

namespace {

// Cluster numbers renamed 0, 1, ... in order of first appearance; `count` = number of clusters.
std::vector<int> canonical(const Partition& p, int* count) {
  std::map<int, int> to;
  std::vector<int> out;
  out.reserve(p.size());
  for (int c : p) {
    auto [it, fresh] = to.emplace(c, static_cast<int>(to.size()));
    (void)fresh;
    out.push_back(it->second);
  }
  if (count != nullptr) *count = static_cast<int>(to.size());
  return out;
}

double pairs(double x) { return x * (x - 1.0) / 2.0; }

}  // namespace

double turbo_mq(const Digraph& g, const Partition& p) {
  if (static_cast<int>(p.size()) != g.size()) return 0.0;
  int k = 0;
  const auto c = canonical(p, &k);
  std::vector<double> inner(static_cast<std::size_t>(k), 0.0), outer(static_cast<std::size_t>(k), 0.0);
  for (int v = 0; v < g.size(); ++v) {
    for (int w : g.out[static_cast<std::size_t>(v)]) {
      auto cv = static_cast<std::size_t>(c[static_cast<std::size_t>(v)]);
      auto cw = static_cast<std::size_t>(c[static_cast<std::size_t>(w)]);
      if (cv == cw) {
        inner[cv] += 1.0;
      } else {
        outer[cv] += 1.0;
        outer[cw] += 1.0;
      }
    }
  }
  double mq = 0;
  for (std::size_t i = 0; i < inner.size(); ++i) {
    if (inner[i] > 0) mq += 2.0 * inner[i] / (2.0 * inner[i] + outer[i]);
  }
  return mq;
}

int mojo_moves(const Partition& a, const Partition& b) {
  if (a.size() != b.size()) return -1;
  int la = 0;
  int lb = 0;
  const auto ca = canonical(a, &la);
  const auto cb = canonical(b, &lb);
  // v[i][k]: items of A's cluster i in B's cluster k. Each A cluster goes to a B cluster where most of its
  // items already are (the others move); clusters sent to the same B cluster are joined, so as many B
  // clusters as possible receive one: a maximum matching on those best targets.
  std::vector<std::vector<int>> v(static_cast<std::size_t>(la), std::vector<int>(static_cast<std::size_t>(lb), 0));
  for (std::size_t x = 0; x < ca.size(); ++x) ++v[static_cast<std::size_t>(ca[x])][static_cast<std::size_t>(cb[x])];
  int kept = 0;
  std::vector<std::vector<int>> best(static_cast<std::size_t>(la));
  for (std::size_t i = 0; i < v.size(); ++i) {
    int s = *std::max_element(v[i].begin(), v[i].end());
    kept += s;
    for (std::size_t k = 0; k < v[i].size(); ++k) {
      if (v[i][k] == s) best[i].push_back(static_cast<int>(k));
    }
  }
  std::vector<int> owner(static_cast<std::size_t>(lb), -1);  // B cluster → A cluster matched to it
  std::function<bool(int, std::vector<char>&)> augment = [&](int i, std::vector<char>& seen) {
    for (int k : best[static_cast<std::size_t>(i)]) {
      if (seen[static_cast<std::size_t>(k)] != 0) continue;
      seen[static_cast<std::size_t>(k)] = 1;
      if (owner[static_cast<std::size_t>(k)] == -1 || augment(owner[static_cast<std::size_t>(k)], seen)) {
        owner[static_cast<std::size_t>(k)] = i;
        return true;
      }
    }
    return false;
  };
  int matched = 0;
  for (int i = 0; i < la; ++i) {
    std::vector<char> seen(static_cast<std::size_t>(lb), 0);
    if (augment(i, seen)) ++matched;
  }
  const int moves = static_cast<int>(a.size()) - kept;
  const int joins = la - matched;
  return moves + joins;
}

int mojo(const Partition& a, const Partition& b) { return std::min(mojo_moves(a, b), mojo_moves(b, a)); }

int mojo_max(const Partition& reference) {
  int m = 0;
  const auto c = canonical(reference, &m);
  std::vector<int> sizes(static_cast<std::size_t>(m), 0);
  for (int x : c) ++sizes[static_cast<std::size_t>(x)];
  std::sort(sizes.rbegin(), sizes.rend());
  // max over A of mno(A, B) = n − min over j of (j + size of B's (j+1)-th largest cluster), j = 0..m.
  int best = m;  // j = m: every cluster counted, nothing left
  for (int j = 0; j < m; ++j) best = std::min(best, j + sizes[static_cast<std::size_t>(j)]);
  return static_cast<int>(reference.size()) - best;
}

double mojofm(const Partition& a, const Partition& reference) {
  const int mx = mojo_max(reference);
  if (mx <= 0) return 100.0;
  const int mno = mojo_moves(a, reference);
  if (mno < 0) return 0.0;
  return 100.0 * (1.0 - static_cast<double>(mno) / static_cast<double>(mx));
}

double adjusted_rand(const Partition& a, const Partition& b) {
  if (a.size() != b.size()) return 0.0;
  int la = 0;
  int lb = 0;
  const auto ca = canonical(a, &la);
  const auto cb = canonical(b, &lb);
  std::map<std::pair<int, int>, double> cell;
  std::vector<double> rows(static_cast<std::size_t>(la), 0.0), cols(static_cast<std::size_t>(lb), 0.0);
  for (std::size_t x = 0; x < ca.size(); ++x) {
    cell[{ca[x], cb[x]}] += 1.0;
    rows[static_cast<std::size_t>(ca[x])] += 1.0;
    cols[static_cast<std::size_t>(cb[x])] += 1.0;
  }
  double index = 0, sa = 0, sb = 0;
  for (const auto& [_, n] : cell) index += pairs(n);
  for (double r : rows) sa += pairs(r);
  for (double c : cols) sb += pairs(c);
  const double total = pairs(static_cast<double>(ca.size()));
  const double expected = total > 0 ? sa * sb / total : 0.0;
  const double max_index = (sa + sb) / 2.0;
  if (max_index - expected == 0.0) return ca == cb ? 1.0 : 0.0;
  return (index - expected) / (max_index - expected);
}

}  // namespace kk::base
