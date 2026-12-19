// Graph algorithms over the schema (docs/adr/0058).
#include "kk/base/graph.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>

namespace kk::base {

namespace {

std::size_t u(int v) { return static_cast<std::size_t>(v); }

// Nodes reachable from `root` in reverse postorder (iterative DFS, successors in order).
std::vector<int> reverse_postorder(const Digraph& g, int root) {
  std::vector<int> post;
  std::vector<char> seen(u(g.size()), 0);
  std::vector<std::pair<int, std::size_t>> stack{{root, 0}};
  seen[u(root)] = 1;
  while (!stack.empty()) {
    auto& [v, e] = stack.back();
    const auto& next = g.out[u(v)];
    if (e < next.size()) {
      int w = next[e++];
      if (seen[u(w)] == 0) {
        seen[u(w)] = 1;
        stack.emplace_back(w, 0);
      }
      continue;
    }
    post.push_back(v);
    stack.pop_back();
  }
  std::reverse(post.begin(), post.end());
  return post;
}

}  // namespace

Digraph make_digraph(int n, const std::vector<std::pair<int, int>>& edges) {
  std::vector<std::set<int>> out(u(std::max(n, 0)));
  for (const auto& [a, b] : edges) {
    if (a < 0 || b < 0 || a >= n || b >= n || a == b) continue;
    out[u(a)].insert(b);
  }
  Digraph g;
  for (const auto& s : out) g.out.emplace_back(s.begin(), s.end());
  return g;
}

std::vector<std::vector<int>> strong_components(const Digraph& g) {
  const int n = g.size();
  std::vector<int> index(u(n), -1), low(u(n), 0);
  std::vector<char> on_stack(u(n), 0);
  std::vector<int> stack;
  std::vector<std::vector<int>> out;
  int next = 0;
  for (int root = 0; root < n; ++root) {
    if (index[u(root)] != -1) continue;
    std::vector<std::pair<int, std::size_t>> call{{root, 0}};
    index[u(root)] = low[u(root)] = next++;
    stack.push_back(root);
    on_stack[u(root)] = 1;
    while (!call.empty()) {
      auto& [v, e] = call.back();
      const auto& edges = g.out[u(v)];
      if (e < edges.size()) {
        int w = edges[e++];
        if (index[u(w)] == -1) {
          index[u(w)] = low[u(w)] = next++;
          stack.push_back(w);
          on_stack[u(w)] = 1;
          call.emplace_back(w, 0);
        } else if (on_stack[u(w)] != 0) {
          low[u(v)] = std::min(low[u(v)], index[u(w)]);
        }
        continue;
      }
      if (low[u(v)] == index[u(v)]) {
        std::vector<int> comp;
        int w = -1;
        do {
          w = stack.back();
          stack.pop_back();
          on_stack[u(w)] = 0;
          comp.push_back(w);
        } while (w != v);
        std::sort(comp.begin(), comp.end());
        out.push_back(std::move(comp));
      }
      int done = v;
      call.pop_back();
      if (!call.empty()) {
        int parent = call.back().first;
        low[u(parent)] = std::min(low[u(parent)], low[u(done)]);
      }
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<std::pair<int, int>> transitive_edges(const Digraph& g) {
  const auto comps = strong_components(g);
  const std::size_t c = comps.size();
  std::vector<int> comp_of(u(g.size()), 0);
  for (std::size_t i = 0; i < c; ++i) {
    for (int v : comps[i]) comp_of[u(v)] = static_cast<int>(i);
  }
  // The condensation (a DAG) and, per component, the components reachable by a path of length >= 1.
  std::vector<std::set<int>> succ(c);
  for (int v = 0; v < g.size(); ++v) {
    for (int w : g.out[u(v)]) {
      if (comp_of[u(v)] != comp_of[u(w)]) succ[u(comp_of[u(v)])].insert(comp_of[u(w)]);
    }
  }
  std::vector<std::vector<char>> reach(c, std::vector<char>(c, 0));
  std::vector<char> done(c, 0);
  for (std::size_t s = 0; s < c; ++s) {
    // Iterative DFS in postorder: a component's reach is the union over its successors.
    std::vector<std::pair<int, bool>> stack{{static_cast<int>(s), false}};
    while (!stack.empty()) {
      auto [x, expanded] = stack.back();
      stack.pop_back();
      if (done[u(x)] != 0) continue;
      if (!expanded) {
        stack.emplace_back(x, true);
        for (int y : succ[u(x)]) {
          if (done[u(y)] == 0) stack.emplace_back(y, false);
        }
        continue;
      }
      for (int y : succ[u(x)]) {
        reach[u(x)][u(y)] = 1;
        for (std::size_t z = 0; z < c; ++z) {
          if (reach[u(y)][z] != 0) reach[u(x)][z] = 1;
        }
      }
      done[u(x)] = 1;
    }
  }
  auto implied = [&](int a, int b) {  // components: b reachable from another successor of a
    for (int w : succ[u(a)]) {
      if (w != b && reach[u(w)][u(b)] != 0) return true;
    }
    return false;
  };
  std::vector<std::pair<int, int>> out;
  for (int v = 0; v < g.size(); ++v) {
    for (int w : g.out[u(v)]) {
      int a = comp_of[u(v)];
      int b = comp_of[u(w)];
      if (a != b && implied(a, b)) out.emplace_back(v, w);
    }
  }
  return out;
}

std::vector<int> immediate_dominators(const Digraph& g, int root) {
  const int n = g.size();
  std::vector<int> idom(u(n), -1);
  if (root < 0 || root >= n) return idom;
  const auto order = reverse_postorder(g, root);
  std::vector<int> rpo_index(u(n), -1);
  for (std::size_t i = 0; i < order.size(); ++i) rpo_index[u(order[i])] = static_cast<int>(i);
  std::vector<std::vector<int>> preds(u(n));
  for (int v = 0; v < n; ++v) {
    if (rpo_index[u(v)] == -1) continue;
    for (int w : g.out[u(v)]) preds[u(w)].push_back(v);
  }
  auto intersect = [&](int a, int b) {
    while (a != b) {
      while (rpo_index[u(a)] > rpo_index[u(b)]) a = idom[u(a)];
      while (rpo_index[u(b)] > rpo_index[u(a)]) b = idom[u(b)];
    }
    return a;
  };
  idom[u(root)] = root;
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t i = 1; i < order.size(); ++i) {
      int v = order[i];
      int nd = -1;
      for (int p : preds[u(v)]) {
        if (idom[u(p)] == -1) continue;
        nd = nd == -1 ? p : intersect(p, nd);
      }
      if (nd != -1 && idom[u(v)] != nd) {
        idom[u(v)] = nd;
        changed = true;
      }
    }
  }
  return idom;
}

CutPoints cut_points(const Digraph& g) {
  const int n = g.size();
  std::vector<std::set<int>> adj(u(n));
  for (int v = 0; v < n; ++v) {
    for (int w : g.out[u(v)]) {
      adj[u(v)].insert(w);
      adj[u(w)].insert(v);
    }
  }
  std::vector<std::vector<int>> nb;
  for (const auto& s : adj) nb.emplace_back(s.begin(), s.end());
  std::vector<int> disc(u(n), -1), low(u(n), 0), parent(u(n), -1);
  std::set<int> art;
  std::vector<std::pair<int, int>> bridges;
  int time = 0;
  for (int root = 0; root < n; ++root) {
    if (disc[u(root)] != -1) continue;
    int root_children = 0;
    std::vector<std::pair<int, std::size_t>> stack{{root, 0}};
    disc[u(root)] = low[u(root)] = time++;
    while (!stack.empty()) {
      auto& [v, e] = stack.back();
      if (e < nb[u(v)].size()) {
        int w = nb[u(v)][e++];
        if (disc[u(w)] == -1) {
          parent[u(w)] = v;
          if (v == root) ++root_children;
          disc[u(w)] = low[u(w)] = time++;
          stack.emplace_back(w, 0);
        } else if (w != parent[u(v)]) {
          low[u(v)] = std::min(low[u(v)], disc[u(w)]);
        }
        continue;
      }
      int done = v;
      stack.pop_back();
      if (stack.empty()) break;
      int p = stack.back().first;
      low[u(p)] = std::min(low[u(p)], low[u(done)]);
      if (p != root && low[u(done)] >= disc[u(p)]) art.insert(p);
      if (low[u(done)] > disc[u(p)]) bridges.emplace_back(std::min(p, done), std::max(p, done));
    }
    if (root_children > 1) art.insert(root);
  }
  std::sort(bridges.begin(), bridges.end());
  return {{art.begin(), art.end()}, bridges};
}

std::vector<double> pagerank(const Digraph& g, double damping, int max_rounds, double tolerance) {
  const int n = g.size();
  if (n == 0) return {};
  const double nn = static_cast<double>(n);
  std::vector<double> r(u(n), 1.0 / nn);
  std::vector<double> next(u(n), 0.0);
  for (int round = 0; round < max_rounds; ++round) {
    double dangling = 0;
    for (int v = 0; v < n; ++v) {
      if (g.out[u(v)].empty()) dangling += r[u(v)];
    }
    std::fill(next.begin(), next.end(), (1.0 - damping) / nn + damping * dangling / nn);
    for (int v = 0; v < n; ++v) {
      const auto& out = g.out[u(v)];
      if (out.empty()) continue;
      const double share = damping * r[u(v)] / static_cast<double>(out.size());
      for (int w : out) next[u(w)] += share;
    }
    double change = 0;
    for (int v = 0; v < n; ++v) change += std::abs(next[u(v)] - r[u(v)]);
    r.swap(next);
    if (change < tolerance) break;
  }
  double sum = 0;
  for (double x : r) sum += x;
  if (sum > 0) {
    for (double& x : r) x /= sum;
  }
  return r;
}

}  // namespace kk::base
