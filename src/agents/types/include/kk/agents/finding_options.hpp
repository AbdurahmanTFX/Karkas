#pragma once
// From the words of a request to the parts of the project (docs/adr/0095).
#include <cstddef>
#include <optional>
#include <string>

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

}  // namespace kk::agents
