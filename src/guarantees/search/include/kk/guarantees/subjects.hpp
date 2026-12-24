#pragma once
// The parts of a project as the subjects of a search (docs/adr/0095).
#include <vector>

#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/search.hpp"

namespace kk::guarantees {

// One a part, in the order of the assembly; a part without a formula too.
std::vector<Subject> subjects_of(const Assembly& a);

}  // namespace kk::guarantees
