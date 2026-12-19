// Leiden communities (docs/adr/0060).
#include "kk/base/cluster.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <map>
#include <utility>

namespace kk::base {

namespace {

constexpr double kEps = 1e-12;

std::size_t u(int v) { return static_cast<std::size_t>(v); }

// One level of the algorithm: nodes (aggregated communities after the first level), their strength (the
// weight of every original edge end inside them) and the weights between them.
struct Level {
  int n = 0;
  std::vector<std::vector<std::pair<int, double>>> adj;  // sorted by neighbour, no self loops
  std::vector<double> k;
};

Level first_level(int n, const std::vector<WeightedEdge>& edges) {
  Level g;
  g.n = n;
  g.k.assign(u(n), 0.0);
  std::vector<std::map<int, double>> w(u(n));
  for (const auto& e : edges) {
    if (e.a < 0 || e.b < 0 || e.a >= n || e.b >= n || !(e.w > 0)) continue;
    g.k[u(e.a)] += e.w;
    g.k[u(e.b)] += e.w;
    if (e.a == e.b) continue;  // a self loop counts in the strength only
    w[u(e.a)][e.b] += e.w;
    w[u(e.b)][e.a] += e.w;
  }
  g.adj.resize(u(n));
  for (int v = 0; v < n; ++v) g.adj[u(v)].assign(w[u(v)].begin(), w[u(v)].end());
  return g;
}

// Weight from v to every community among its neighbours, the communities in increasing order.
std::vector<std::pair<int, double>> weights_to(const Level& g, int v, const std::vector<int>& part) {
  std::map<int, double> to;
  for (const auto& [x, w] : g.adj[u(v)]) to[part[u(x)]] += w;
  return {to.begin(), to.end()};
}

// Moves nodes to the neighbouring community with the largest gain of modularity until none moves
// (the fast local moving of Leiden: only the neighbours of a moved node are visited again).
void local_move(const Level& g, std::vector<int>& part, double m2, double gamma) {
  const int n = g.n;
  std::vector<double> tot(u(n), 0.0);
  std::vector<int> count(u(n), 0);
  for (int v = 0; v < n; ++v) {
    tot[u(part[u(v)])] += g.k[u(v)];
    ++count[u(part[u(v)])];
  }
  std::vector<int> empty;
  for (int c = n - 1; c >= 0; --c) {
    if (count[u(c)] == 0) empty.push_back(c);
  }
  std::deque<int> queue;
  std::vector<char> queued(u(n), 1);
  for (int v = 0; v < n; ++v) queue.push_back(v);
  while (!queue.empty()) {
    int v = queue.front();
    queue.pop_front();
    queued[u(v)] = 0;
    const int old = part[u(v)];
    const double kv = g.k[u(v)];
    auto to = weights_to(g, v, part);
    tot[u(old)] -= kv;
    --count[u(old)];
    auto gain = [&](int c, double w) { return w - gamma * kv * tot[u(c)] / m2; };
    double w_old = 0;
    for (const auto& [c, w] : to) {
      if (c == old) w_old = w;
    }
    int best = old;
    double best_gain = gain(old, w_old);
    for (const auto& [c, w] : to) {
      if (c == old) continue;
      double gc = gain(c, w);
      if (gc > best_gain + kEps) {
        best = c;
        best_gain = gc;
      }
    }
    if (best_gain < -kEps && count[u(old)] > 0 && !empty.empty()) {  // better alone than anywhere
      best = empty.back();
      empty.pop_back();
    }
    if (count[u(old)] == 0 && best != old) empty.push_back(old);
    part[u(v)] = best;
    tot[u(best)] += kv;
    ++count[u(best)];
    if (best == old) continue;
    for (const auto& [x, w] : g.adj[u(v)]) {
      if (part[u(x)] != best && queued[u(x)] == 0) {
        queued[u(x)] = 1;
        queue.push_back(x);
      }
    }
  }
}

// Refinement: inside each community, nodes start alone and join well connected sub-communities of the same
// community; a node that others joined, or that joined one, does not move again.
std::vector<int> refine(const Level& g, const std::vector<int>& part, double m2, double gamma) {
  const int n = g.n;
  std::vector<int> ref(u(n));
  std::vector<double> tot_r(u(n), 0.0), ext_r(u(n), 0.0), tot_c(u(n), 0.0);
  std::vector<char> alone(u(n), 1);
  for (int v = 0; v < n; ++v) {
    ref[u(v)] = v;
    tot_r[u(v)] = g.k[u(v)];
    tot_c[u(part[u(v)])] += g.k[u(v)];
    for (const auto& [x, w] : g.adj[u(v)]) {
      if (part[u(x)] == part[u(v)]) ext_r[u(v)] += w;  // weight to the rest of its community
    }
  }
  for (int v = 0; v < n; ++v) {
    if (alone[u(v)] == 0) continue;
    const int c = part[u(v)];
    const double kv = g.k[u(v)];
    const double rest = tot_c[u(c)] - kv;
    if (ext_r[u(v)] + kEps < gamma * kv * rest / m2) continue;  // v is not well connected to its community
    std::map<int, double> to;  // refined sub-communities of c next to v
    for (const auto& [x, w] : g.adj[u(v)]) {
      if (part[u(x)] == c && ref[u(x)] != ref[u(v)]) to[ref[u(x)]] += w;
    }
    int best = -1;
    double best_gain = -kEps;
    for (const auto& [s, w] : to) {
      if (ext_r[u(s)] + kEps < gamma * tot_r[u(s)] * (tot_c[u(c)] - tot_r[u(s)]) / m2) continue;  // s not well connected
      double gs = w - gamma * kv * tot_r[u(s)] / m2;
      if (gs > best_gain + kEps) {
        best = s;
        best_gain = gs;
      }
    }
    if (best < 0) continue;
    const double w_vs = to[best];
    ext_r[u(best)] = ext_r[u(best)] + ext_r[u(v)] - 2.0 * w_vs;
    tot_r[u(best)] += kv;
    tot_r[u(v)] = 0;
    ref[u(v)] = best;
    alone[u(v)] = 0;
    alone[u(best)] = 0;
  }
  return ref;
}

// Numbers 0, 1, ... in order of first appearance; returns the count.
int renumber(std::vector<int>& labels) {
  std::map<int, int> to;
  for (auto& l : labels) l = to.emplace(l, static_cast<int>(to.size())).first->second;
  return static_cast<int>(to.size());
}

Level aggregate(const Level& g, const std::vector<int>& ref, int count) {
  Level a;
  a.n = count;
  a.k.assign(u(count), 0.0);
  std::vector<std::map<int, double>> w(u(count));
  for (int v = 0; v < g.n; ++v) {
    a.k[u(ref[u(v)])] += g.k[u(v)];
    for (const auto& [x, wx] : g.adj[u(v)]) {
      if (ref[u(v)] != ref[u(x)]) w[u(ref[u(v)])][ref[u(x)]] += wx;
    }
  }
  a.adj.resize(u(count));
  for (int c = 0; c < count; ++c) a.adj[u(c)].assign(w[u(c)].begin(), w[u(c)].end());
  return a;
}

}  // namespace

std::vector<int> leiden(int n, const std::vector<WeightedEdge>& edges, double resolution) {
  if (n <= 0) return {};
  Level g = first_level(n, edges);
  double m2 = 0;
  for (double k : g.k) m2 += k;
  std::vector<int> membership(u(n));  // original node → node of the current level
  for (int v = 0; v < n; ++v) membership[u(v)] = v;
  std::vector<int> part(u(n));
  for (int v = 0; v < n; ++v) part[u(v)] = v;
  if (m2 > 0) {
    for (int round = 0; round < 64; ++round) {
      local_move(g, part, m2, resolution);
      std::vector<int> communities = part;
      if (renumber(communities) == g.n) break;  // every node its own community: done
      auto ref = refine(g, part, m2, resolution);
      const int count = renumber(ref);
      if (count == g.n) break;  // nothing to aggregate any more
      std::vector<int> next(u(count));
      for (int v = 0; v < g.n; ++v) next[u(ref[u(v)])] = part[u(v)];
      renumber(next);
      for (auto& m : membership) m = ref[u(m)];
      g = aggregate(g, ref, count);
      part = std::move(next);
    }
  }
  std::vector<int> out(u(n));
  for (int v = 0; v < n; ++v) out[u(v)] = part[u(membership[u(v)])];
  // Every community connected: split one that is not into its connected parts (in the original graph).
  std::vector<std::vector<int>> adj(u(n));
  for (const auto& e : edges) {
    if (e.a < 0 || e.b < 0 || e.a >= n || e.b >= n || !(e.w > 0) || e.a == e.b) continue;
    adj[u(e.a)].push_back(e.b);
    adj[u(e.b)].push_back(e.a);
  }
  std::vector<int> split(u(n), -1);
  int next_label = 0;
  for (int s = 0; s < n; ++s) {
    if (split[u(s)] != -1) continue;
    split[u(s)] = next_label;
    std::vector<int> stack{s};
    while (!stack.empty()) {
      int x = stack.back();
      stack.pop_back();
      for (int y : adj[u(x)]) {
        if (split[u(y)] == -1 && out[u(y)] == out[u(s)]) {
          split[u(y)] = next_label;
          stack.push_back(y);
        }
      }
    }
    ++next_label;
  }
  renumber(split);
  return split;
}

double modularity(int n, const std::vector<WeightedEdge>& edges, const std::vector<int>& community, double resolution) {
  if (n <= 0 || static_cast<int>(community.size()) != n) return 0.0;
  std::map<int, double> inner, tot;
  double m2 = 0;
  for (const auto& e : edges) {
    if (e.a < 0 || e.b < 0 || e.a >= n || e.b >= n || !(e.w > 0)) continue;
    m2 += 2.0 * e.w;
    tot[community[u(e.a)]] += e.w;
    tot[community[u(e.b)]] += e.w;
    if (community[u(e.a)] == community[u(e.b)]) inner[community[u(e.a)]] += 2.0 * e.w;
  }
  if (m2 <= 0) return 0.0;
  double q = 0;
  for (const auto& [c, t] : tot) {
    q += inner[c] / m2 - resolution * (t / m2) * (t / m2);
  }
  return q;
}

}  // namespace kk::base
