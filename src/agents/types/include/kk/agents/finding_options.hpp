#pragma once
// From the words of a request to the parts of the project (docs/adr/0095).
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kk/models/tokens.hpp"

namespace kk::agents {

struct FindingOptions {
  std::string text;               // the request
  bool bug = false;               // something works wrongly
  std::string formula;            // the request in the words of the project already ("repair: ..."): no model translates it
  std::string ticket;             // the runs belong to it
  bool mark = true;               // parts without a formula may get one on the way ([spec] fog)
  std::optional<bool> localize;   // a model reads the first parts of a bug and names the lines; none: [spec] localize
  std::size_t top = 12;           // rows
};

struct Found {
  std::string text;                             // the answer, for the orchestrator or a person
  std::string formula;                          // the request in one line: "repair: decodes(block) @multithread"
  std::map<std::string, std::string> of_block;  // block -> what its worker is told: its parts that were found, the lines a model named
  std::vector<std::string> causes;              // the parts a model named after it read the first ones, the likeliest first
  models::Tokens tokens;                        // of every model that was asked
  double cost = 0;
};

}  // namespace kk::agents
