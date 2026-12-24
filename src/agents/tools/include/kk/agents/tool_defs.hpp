#pragma once
// What a model is told about a tool: its name, description and input schema (appendix C).
#include <string_view>

#include "kk/agents/types.hpp"

namespace kk::agents {

// Tool definitions (input_schema JSON per appendix C).
Tool tool_def(std::string_view name);

}  // namespace kk::agents
