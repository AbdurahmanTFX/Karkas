#pragma once
// The smallest sets of candidates that together cover every need. A need nobody covers whole is covered when every direct
// part of its first word is.
#include <cstddef>
#include <functional>
#include <vector>

#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

class Homes {
 public:
  using Covers = std::function<bool(std::size_t candidate, const project::Claim&)>;
  Homes(const project::Words& words, const std::vector<project::Claim>& need, Covers covers);

  // Sets of 1 to `max_set` of the first `candidates`, smaller ones first, then by the places of their members; none holds
  // another one. At most `max_homes`.
  std::vector<std::vector<std::size_t>> find(std::size_t candidates, std::size_t max_set, std::size_t max_homes);
  // The needs all of the first `candidates` do not cover together.
  std::vector<std::size_t> never(std::size_t candidates);
  [[nodiscard]] bool cut() const { return cut_; }

 private:
  struct Node {
    project::Claim claim;
    std::vector<std::size_t> parts;  // nodes; all of them together stand for this one
  };
  using Mask = std::vector<bool>;  // by node
  std::size_t add(const project::Claim& c, int depth);
  [[nodiscard]] bool holds(std::size_t node, const Mask& m) const;
  [[nodiscard]] bool all(const Mask& m) const;
  [[nodiscard]] Mask mask(std::size_t candidate) const;

  const project::Words& words_;
  Covers covers_;
  std::vector<Node> nodes_;
  std::vector<std::size_t> roots_;  // of the needs
  bool cut_ = false;
};

}  // namespace kk::guarantees
