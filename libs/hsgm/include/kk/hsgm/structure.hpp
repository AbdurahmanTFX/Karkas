#pragma once
// structure (ADR 0058): what classic graph algorithms say about the code blocks — the links a longer path
// already implies, the blocks every dependency path from the entry goes through, the blocks and links
// that hold the schema together, and which blocks are depended upon most.
#include <string>
#include <utility>
#include <vector>

#include "kk/hsgm/input.hpp"

namespace kk::hsgm {

struct Structure {
  int blocks = 0;  // code blocks
  int links = 0;   // edges of the drawn graph (data, event, call, state between code blocks)
  struct Implied {
    std::string from, to, via;  // from -> to is implied by from -> via -> ... -> to
  };
  std::vector<Implied> transitive;  // sorted by from, to
  std::string entry;                // the entry block ("" when the schema has none)
  // Block → the blocks every dependency path from the entry to them goes through it (root excluded),
  // most dominated first, then by id; only blocks that dominate something.
  std::vector<std::pair<std::string, std::vector<std::string>>> dominators;
  std::vector<std::string> articulation;                 // sorted
  std::vector<std::pair<std::string, std::string>> bridges;  // sorted, each pair sorted
  std::vector<std::pair<std::string, double>> rank;      // top 10 by rank, then by id
};

Structure structure(const Input& in);
std::string to_text(const Structure& s);

}  // namespace kk::hsgm
