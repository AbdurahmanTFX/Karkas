#pragma once
// karkas adapt (docs/adr/0061): the architect makes an imported schema meaningful, group by group, top down.
#include <string>

#include "kk/agents/desk.hpp"

namespace kk::agents {

kk::Result<std::string> adapt_estimate(Desk& desk, const std::string& scope_in, bool direct);

kk::Result<std::string> adapt(Desk& desk, const std::string& scope_in, bool direct, bool apply);

}  // namespace kk::agents
