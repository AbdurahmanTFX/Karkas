#pragma once
// The first code of the blocks: testers, workers, the composition root, integration tests (13.1); a small project in one
// session (docs/adr/0092).
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

Result<std::string> implement(Desk& desk, const std::string& target);

// Outside C/C++ (docs/adr/0086): no header to freeze, so a block is written after the blocks it uses, blocks that do not
// wait for each other at the same time; then the entry block, then the stylesheet, which reads the classes the others
// use. What is left broken becomes a ticket: one agent repairs it over all blocks.
Result<std::string> implement_flat(Desk& desk, const std::string& target);

}  // namespace kk::agents
