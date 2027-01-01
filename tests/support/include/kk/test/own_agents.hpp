#pragma once
// The agents of Karkas for a test of them (docs/adr/0128): a program that was built with tests listens to this variable, one that people get has
// no such door.
#include <cstdlib>
#include <map>
#include <string>

#include "kk/test/support.hpp"

namespace kk::test {

class OwnAgents {
 public:
  OwnAgents() : on_("KK_TEST_OWN_AGENTS", "1") {}
  // A program the test starts gets a clean environment (base::run): it has the agents when the test has them.
  static void hand_on(std::map<std::string, std::string>& env) {
    if (const char* on = std::getenv("KK_TEST_OWN_AGENTS")) env["KK_TEST_OWN_AGENTS"] = on;
  }

 private:
  Env on_;
};

}  // namespace kk::test
