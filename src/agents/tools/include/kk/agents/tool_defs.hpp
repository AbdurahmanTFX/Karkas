#pragma once
// What a model is told about a tool: its name, description and input schema (appendix C).
#include <string_view>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/project/model.hpp"

namespace kk::agents {

// Tool definitions (input_schema JSON per appendix C).
Tool tool_def(std::string_view name);
// The descriptions with the folders of a block as this project calls them; what a human pinned (run_tool) keeps its words.
std::vector<Tool> in_own_folders(std::vector<Tool> tools, const project::Dirs& dirs);

}  // namespace kk::agents
