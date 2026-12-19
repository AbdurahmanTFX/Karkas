#pragma once
// What an agent is given to read before its first step (9.2): the view of its place, the api of its neighbours, its files.
#include <cstddef>
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/types.hpp"
#include "kk/core/schema.hpp"

namespace kk::agents {

// The stable context of an agent ends with the pins of the block it works on (docs/adr/0059): its own and the
// nested ones above it; the orchestrator gets the project's.
std::string context_for(Desk& desk, Role role, const std::string& block, const std::string& task = {});

}  // namespace kk::agents
