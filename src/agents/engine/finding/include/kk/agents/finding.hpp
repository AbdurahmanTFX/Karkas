#pragma once
// From the words of a request to the parts of the project (docs/adr/0095): a model says the request in the words of the
// dictionary, the program searches the guarantees. When none answers, the parts whose code speaks of the request get their formula
// and the search runs once more. For a bug a model may read the first parts and name the lines.
#include <map>
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/agents/finding_options.hpp"
#include "kk/base/error.hpp"
#include "kk/models/tokens.hpp"

namespace kk::agents {

struct Found {
  std::string text;                             // the answer, for the orchestrator or a person
  std::string formula;                          // the request in one line: "repair: decodes(block) @multithread"
  std::map<std::string, std::string> of_block;  // block -> what its worker is told: its parts that were found, the lines a model named
  models::Tokens tokens;                        // of every model that was asked
  double cost = 0;
};
// An error when the request could not be said in the words of the project.
Result<Found> find(Desk& desk, const FindingOptions& o);

// Whether a ticket of this project starts with it: [spec] find, a dictionary, and formulas for [spec] find_from of the parts.
bool finds_first(Desk& desk);

}  // namespace kk::agents
