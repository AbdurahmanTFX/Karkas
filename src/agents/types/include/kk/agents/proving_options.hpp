#pragma once
// Which tests are asked about (docs/adr/0095).
#include <string>

namespace kk::agents {

struct ProvingOptions {
  std::string what = {};    // tests that belong to this block or group; "" = all
  bool again = false;       // also tests a model saw with the same guarantees before
  int tests = 0;            // at most so many; 0 = all
  double budget_usd = -1;   // instead of [spec] budget_usd; -1 = that one
};

}  // namespace kk::agents
