#include "kk/project/own_agents.hpp"

#include <cstdlib>

namespace kk::project {

bool own_agents_on() {
#ifdef KK_WITH_TESTS
  // The tests of the agents that are kept. A package is built without them, it has no such door.
  if (const char* v = std::getenv("KK_TEST_OWN_AGENTS"); v != nullptr && *v == '1') return true;
#endif
  return false;
}

}  // namespace kk::project
