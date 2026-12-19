#pragma once
// The design of a project top-down, level by level, by the architect (13.1) and the human's prototype in it (docs/adr/0035).
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/agents/prototype.hpp"

namespace kk::agents {

kk::Result<std::string> design(Desk& desk, const std::string& idea_in, const Sketch* sketch);

kk::Result<std::string> expand(Desk& desk, const std::string& block, bool all, const Sketch* sketch);

}  // namespace kk::agents
