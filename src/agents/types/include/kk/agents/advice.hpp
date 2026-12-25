#pragma once
// The ready blocks a model names for a description (docs/adr/0103).
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/models/tokens.hpp"

namespace kk::agents {

struct Advice {
  std::string node;   // "cache"
  std::string base;   // "sqlite": the description needs the code that stands on it; "" = its own code does
  std::string why;    // what of the description it does
  std::string lacks;  // what of it it does not; "" = nothing
};

struct Advised {
  std::vector<Advice> blocks;  // the best first; none: nothing in the library does what is described
  std::string missing;         // then: what a new block would have to do
  std::string model;           // who answered
  models::Tokens tokens;
  double cost = 0;
};

// The line `karkas shop ask --json` ends with, and the same read by whoever started it; nothing: it is another text. The tokens are not in
// it.
std::string to_json(const Advised& a);
std::optional<Advised> read_advised(std::string_view line);

}  // namespace kk::agents
