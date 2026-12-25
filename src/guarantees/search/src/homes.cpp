#include "homes.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

namespace {
constexpr int kDepth = 4;                    // parts of parts of parts of parts
constexpr std::size_t kMaxSteps = 2'000'000;  // sets looked at before the search gives up
}  // namespace

Homes::Homes(const project::Words& words, const std::vector<project::Claim>& need, Covers covers) : words_(words), covers_(std::move(covers)) {
  for (const auto& q : need) roots_.push_back(add(q, 0));
}

std::size_t Homes::add(const project::Claim& c, int depth) {
  const auto at = nodes_.size();
  nodes_.push_back({c, {}});
  if (depth >= kDepth || c.args.empty()) return at;
  std::vector<std::size_t> parts;
  for (const auto& p : words_.parts_of(c.args.front())) {
    auto q = c;
    q.args.front() = p;
    parts.push_back(add(q, depth + 1));
  }
  nodes_[at].parts = std::move(parts);
  return at;
}

bool Homes::holds(std::size_t node, const Mask& m) const {
  if (m[node]) return true;
  const auto& parts = nodes_[node].parts;
  return !parts.empty() && std::ranges::all_of(parts, [&](std::size_t p) { return holds(p, m); });
}

bool Homes::all(const Mask& m) const {
  return std::ranges::all_of(roots_, [&](std::size_t r) { return holds(r, m); });
}

Homes::Mask Homes::mask(std::size_t candidate) const {
  Mask m(nodes_.size());
  for (std::size_t i = 0; i < nodes_.size(); ++i) m[i] = covers_(candidate, nodes_[i].claim);
  return m;
}

std::vector<std::vector<std::size_t>> Homes::find(std::size_t candidates, std::size_t max_set, std::size_t max_homes) {
  std::vector<std::vector<std::size_t>> out;
  if (roots_.empty()) return out;
  // Who covers nothing is in no smallest set.
  std::vector<std::pair<std::size_t, Mask>> useful;
  for (std::size_t c = 0; c < candidates; ++c) {
    auto m = mask(c);
    if (std::ranges::find(m, true) != m.end()) useful.emplace_back(c, std::move(m));
  }
  auto join = [](Mask a, const Mask& b) {
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = a[i] || b[i];
    return a;
  };
  // What the candidates from i on can still add.
  std::vector<Mask> rest(useful.size() + 1, Mask(nodes_.size()));
  for (auto i = useful.size(); i-- > 0;) rest[i] = join(rest[i + 1], useful[i].second);
  std::size_t steps = 0;
  std::vector<std::size_t> chosen;
  std::function<void(std::size_t, const Mask&, std::size_t)> choose = [&](std::size_t from, const Mask& have, std::size_t left) {
    if (out.size() >= max_homes || cut_) return;
    if (left == 0) {
      if (!all(have)) return;
      std::vector<std::size_t> set;
      for (const auto i : chosen) set.push_back(useful[i].first);
      const bool holds_another = std::ranges::any_of(out, [&](const auto& h) { return std::ranges::includes(set, h); });
      if (!holds_another) out.push_back(std::move(set));
      return;
    }
    for (auto i = from; i + left <= useful.size(); ++i) {
      if (++steps > kMaxSteps) {
        cut_ = true;
        return;
      }
      if (!all(join(have, rest[i]))) return;  // even all that is left does not do it
      chosen.push_back(i);
      choose(i + 1, join(have, useful[i].second), left - 1);
      chosen.pop_back();
    }
  };
  for (std::size_t size = 1; size <= max_set && size <= useful.size(); ++size) choose(0, Mask(nodes_.size()), size);
  return out;
}

std::vector<std::size_t> Homes::never(std::size_t candidates) {
  Mask m(nodes_.size());
  for (std::size_t c = 0; c < candidates; ++c) {
    const auto one = mask(c);
    for (std::size_t i = 0; i < m.size(); ++i) m[i] = m[i] || one[i];
  }
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < roots_.size(); ++i) {
    if (!holds(roots_[i], m)) out.push_back(i);
  }
  return out;
}

}  // namespace kk::guarantees
