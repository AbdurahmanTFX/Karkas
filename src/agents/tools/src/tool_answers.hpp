#pragma once
// What every tool host answers with, the parsed input of a call, and the questions about the schema several roles ask.
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

ToolOutcome ok(std::string s);
ToolOutcome err(std::string s);   // the model reads why and tries again
ToolOutcome done(std::string s);  // ends the run
ToolOutcome from(const Result<std::string>& r);

// The input of a call; `bad` when it is no JSON object.
nlohmann::json parse_input(const ToolCall& c, bool& bad);

// Shared query tools of schema-level agents; nullopt when `name` is none of them. `scope`: the block `view` shows
// when the call names none.
std::optional<ToolOutcome> query_tool(analysis::Index& idx, const std::string& name, const nlohmann::json& in, const std::string& scope);

}  // namespace kk::agents
