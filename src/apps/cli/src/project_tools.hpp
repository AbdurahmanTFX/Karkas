#pragma once
// The tools of the MCP server that look at a project, propose a change or run its checks and tests: `karkas mcp` offers them to a client,
// `karkas talk` to the assistant of the chat (docs/adr/0098).
#include <filesystem>
#include <string>

#include "kk/analysis/index.hpp"
#include "kk/mcp/server.hpp"

namespace kk::cli {

// who: whose proposals the changes are (`from` of C-NNNN).
mcp::ServerOptions project_tools(const std::filesystem::path& root, analysis::Index& idx, const std::string& who);

}  // namespace kk::cli
