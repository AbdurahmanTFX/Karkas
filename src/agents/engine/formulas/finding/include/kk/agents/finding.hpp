#pragma once
// From the words of a request to the parts of the project (docs/adr/0095): a model says the request in the words of the
// dictionary, the program searches the guarantees. When none answers, the parts whose code speaks of the request get their formula
// and the search runs once more. For a bug a model may read the first parts and name the lines.
#include "kk/agents/desk.hpp"
#include "kk/agents/finding_options.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

// An error when the request could not be said in the words of the project.
Result<Found> find(Desk& desk, const FindingOptions& o);

// Whether a ticket of this project starts with it: [spec] find, a dictionary, and formulas for [spec] find_from of the parts.
bool finds_first(Desk& desk);

}  // namespace kk::agents
