#pragma once
// The human's word: L0, the api/ of the blocks, a change of the cards; and what the program does after it (12.3, 13.1).
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

Result<std::string> approve(Desk& desk, const std::string& what, const std::string& block = "");

Result<std::string> reject(Desk& desk, const std::string& change_id);

}  // namespace kk::agents
