#pragma once
// A leaf divided into small narrow parts (docs/adr/0095): which functions belong together, which part each one is in, and
// whether a part still is what it was. Nothing here asks a model or writes a file.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/project/model.hpp"

namespace kk::guarantees {

struct PartLimits {
  int small = 60;   // lines; a smaller part joins the one it is tied to most
  int large = 400;  // a larger one is divided
};

// The parts of a block with the units of each. A block without `part` lines is one part named after it.
struct BlockParts {
  struct Part {
    std::string name;
    std::vector<std::size_t> units;  // of the graph, in its order
    int lines = 0;
    bool declared = false;  // the card has a line for it
  };
  std::string block;
  std::vector<Part> parts;              // in the order of the card
  std::vector<std::string> missing;     // names on the card nothing in the code answers to
  std::vector<std::size_t> unlisted;    // units no line names, neither themselves nor by their class or their file
  [[nodiscard]] const Part* find(std::string_view name) const;
  [[nodiscard]] int part_of(std::size_t unit) const;  // index of the part, -1: no unit of this block
};

// Where a unit belongs: the part that names it, its class, its file; the part that names nothing; else the part it is tied to
// most, with equal ties the first on the card.
BlockParts parts_of(const analysis::UnitGraph& g, const project::Block& b);

// The hash of what some units say: their names and their code. The same whatever file they stand in.
std::string units_hash(const analysis::UnitGraph& g, const std::vector<std::size_t>& units);

struct Division {
  std::vector<project::PartDecl> parts;
  std::vector<std::string> notes;  // "sequences: 900 lines, ... " what a person should know
};
// A division for a block that has none: small blocks are one part, files are parts, a large file falls apart where its
// functions are tied least. Functions that call each other in a circle stay together.
Division divide(const analysis::UnitGraph& g, std::string_view block, const PartLimits& limits = {});
// The division a card has, kept: names that are gone leave, parts without any code leave, parts that grew too large are
// divided further when `split` is set. Formulas stay with their part.
Division keep(const analysis::UnitGraph& g, const project::Block& b, bool split, const PartLimits& limits = {});

// Functions that call each other in a circle and lie in several parts of the block.
std::vector<std::vector<std::size_t>> cut_circles(const analysis::UnitGraph& g, const BlockParts& p);

}  // namespace kk::guarantees
