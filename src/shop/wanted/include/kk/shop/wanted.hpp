#pragma once
// A block somebody describes beside the ready ones (docs/adr/0103): roughly, in a few words, or exactly, by its functions and what it
// guarantees. No model is asked, so it may be looked up with every letter typed, and it answers the same each time.
#include <cstddef>
#include <string>
#include <vector>

#include "kk/project/claim.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"

namespace kk::shop {

// The blocks that are looked at at all; "" = any.
struct Filter {
  std::string group;     // what they are about: "data", "kit"
  std::string language;  // they have code in it, of a kit something it brings
  std::string base;      // they have code that stands on it, or something that comes along has
  bool operator==(const Filter&) const = default;
};
bool passes(const Catalogue& c, const Node& n, const Filter& f);

struct Wanted {
  std::string words;                   // "keeps pages for a minute"
  std::vector<std::string> functions;  // "put(key, value) -> void", or only "put"
  std::vector<std::string> gives;      // in plain words, as a claim "keeps(session)", or as one of a node, "cache.G3"
  Filter filter;
  [[nodiscard]] bool described() const;  // more than a filter was said
  bool operator==(const Wanted&) const = default;
};

enum class Match { No, Near, Yes };

// One line of the description, and what a node has for it.
struct Row {
  std::string asked;
  Match match = Match::No;
  std::string node;     // who has it: the node itself, or one that comes along with it
  std::size_t at = 0;   // block->ports[at] or block->gives[at] there
  std::string base;     // no guarantee says it, its code on this base gives it: "sqlite"
};

struct Hit {
  const Node* node = nullptr;
  double score = 0;            // 0 to 1, what the hits are ordered by
  // The words ask for what only the code on a base gives ("survives a restart"): which base, and which block has it, the node itself or
  // one that comes along with it.
  std::string base, base_node;
  std::vector<Row> functions;  // one for each that was asked for, in their order
  std::vector<Row> gives;
  [[nodiscard]] std::size_t met() const;  // lines it has something for
};

// What has to do with the description, the best first. Nothing described: every node the filter lets through, by name.
std::vector<Hit> match(const Catalogue& c, const Wanted& w);
// The smallest choices of nodes that give all the guarantees of the description somebody has: for one that no single node answers.
Choice together(const Catalogue& c, const Wanted& w, std::size_t most = 4);

// The languages all of these nodes have code in, what they bring counted too: cpp, javascript, python.
std::vector<std::string> languages_of(const Catalogue& c, const std::vector<std::string>& nodes);

// The description as text, line by line: for a model, for the chat.
std::string to_text(const Wanted& w);

}  // namespace kk::shop
