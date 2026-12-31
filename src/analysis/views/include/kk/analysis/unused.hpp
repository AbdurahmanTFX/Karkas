#pragma once
// Functions of a block that nobody outside of it names (docs/adr/0125): a block of the library brings more than one project needs.
#include <string>
#include <vector>

#include "kk/analysis/index.hpp"

namespace kk::analysis {

// In the order of the card, read from the code outside of the block, tests and examples left out. Inside of a function a name counts where it is
// called or handed on (pager.last), everywhere else (a page, a script, a language whose calls nobody reads) wherever it stands: what is told here is not used, not
// everything that is not used is told. `idx` is up to date (Index::update).
std::vector<std::string> unused_functions(Index& idx, const project::Block& b);
std::string unused_line(const std::vector<std::string>& functions);  // "not used here: pages(), last()"; "" for none

}  // namespace kk::analysis
