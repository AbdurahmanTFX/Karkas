#pragma once
// Who reads the data a block makes without a link to it (docs/adr/0091): another block passes it on, and only the cards tell. A change
// of its shape reaches these blocks as well (bugs.txt 37).
#include <string>
#include <vector>

#include "kk/project/schema.hpp"

namespace kk::analysis {

struct Passed {
  std::string from, to;  // the block that makes it, the one that gets it
  std::string ends;      // "rules.shift:create -> ui.hud:render(shift)"
};
// In a language without declared types, by the blocks that get it. A part of a parameter whose keys a note names counts as well:
// draw(model) with "model: { shift, owner }" gets what shift:create returns. In every language: what a block of the library works with
// (takes= of its line origin).
std::vector<Passed> passed_data(const project::Schema& schema);

}  // namespace kk::analysis
