#pragma once
// The design of a project top-down, level by level, by the architect (13.1) and the human's prototype in it (docs/adr/0035).
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

Result<std::string> design(Desk& desk, const std::string& idea_in, const Sketch* sketch);

Result<std::string> expand(Desk& desk, const std::string& block, bool all, const Sketch* sketch);

}  // namespace kk::agents
