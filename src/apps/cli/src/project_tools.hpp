#pragma once
// The tools of the MCP server that look at a project, propose a change or run its checks and tests: `karkas mcp` offers them to a client,
// `karkas talk` to the assistant of the chat (docs/adr/0098).
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/mcp/server.hpp"

namespace kk::cli {

// who: whose proposals the changes are (`from` of C-NNNN).
// Cuts a piece out of the box of uncut code (docs/adr/0124): kk_cut and `karkas cut`. In mode tool with auto_approve its card is written at
// once, no line of the code is another one; else the change waits for the person.
Result<std::string> cut_piece(const std::filesystem::path& root, const std::string& who, const std::vector<std::string>& what, const std::string& id, const std::string& purpose);
mcp::ServerOptions project_tools(const std::filesystem::path& root, analysis::Index& idx, const std::string& who);

}  // namespace kk::cli
