#pragma once
// A request and its answer as JSON text, the shape the MCP clients and the Hub get them in.
#include <string>

#include "kk/base/error.hpp"
#include "kk/models/types.hpp"

namespace kk::models {

// The request of a turn as JSON text: {"id", "system", "tools": [...], "messages": [...]}.
std::string turn_request_json(const Request& req, const std::string& id);

// A client's answer ({"text", "calls"}) as the Response the engine reads.
Result<Response> turn_response(const std::string& answer_json, const std::string& id, const std::string& model);

}  // namespace kk::models
