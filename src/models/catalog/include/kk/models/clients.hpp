#pragma once
// The MCP clients Karkas can connect: their ids and names, their programs and the model each one runs.
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/config.hpp"

namespace kk::models {

class IHttpTransport;

struct DiscoverOptions {
  std::filesystem::path project_root;  // optional: check which MCP clients are already connected
  bool probe_local = true;             // probe local HTTP ports
  int probe_timeout_ms = 350;          // fast localhost probe timeout
  // Test hooks (nullptr / nullopt = use real OS & CurlTransport):
  IHttpTransport* http = nullptr;
  std::function<std::optional<std::string>(std::string_view)> get_env;
  std::function<std::string(const std::string&)> find_exe;
  std::optional<std::filesystem::path> home;
  std::optional<std::filesystem::path> config_home;
};

// The model an MCP client runs when Karkas names none, from the client's own settings (Antigravity, Codex); "" = not known.
std::string client_model(std::string_view client, const DiscoverOptions& opts = {});

// The MCP clients Karkas can connect, in the order the GUI offers them (one list for discovery,
// connection, the GUI and the CLI).
struct McpClientKind {
  std::string id;    // "agy", "cursor", "vscode", "codex", "gemini", "claude", ...
  std::string name;  // "Antigravity", "Cursor", ...
};
const std::vector<McpClientKind>& mcp_client_kinds();

// Display name of a client id ("agy" -> "Antigravity"); the id itself when unknown.
std::string mcp_client_name(std::string_view id);

// The client id of an MCP initialize clientInfo.name ("claude-code" -> "claude", "cursor-vscode" -> "cursor",
// "Visual Studio Code" -> "vscode", "codex-mcp-client" -> "codex"); "" when unknown (ADR 0056).
std::string mcp_client_from_info(std::string_view client_info_name);

// The model an MCP tier asks its client to run: its model, or "" when that is only a display name
// ("Antigravity", "Claude Code": what connect_mcp_client and the GUI wrote there before ADR 0056).
std::string mcp_tier_model(const project::ModelTier& tier);

// What a tier's runs are journaled and shown as: the model, or for an MCP tier without one the client's name.
std::string tier_display_model(const project::ModelTier& tier);

// The program of a client: in PATH, or where npm, fnm and the clients' installers put it (base::find_installed).
std::string find_client_program(const std::string& name, const DiscoverOptions& opts = {});

// The variable `karkas mcp` sets for the engines it starts.
inline constexpr const char* kServedByClient = "KARKAS_SERVED_BY_CLIENT";

// In the environment of a headless session Karkas starts: the project whose turns it serves, and the client it is. A
// `karkas mcp` with them serves that project and only the agents' turns, whatever project the client's own config names
// (Antigravity reads only the user's config, which holds one karkas for all projects; docs/adr/0090).
inline constexpr const char* kServeProject = "KARKAS_SERVE_PROJECT";
inline constexpr const char* kServeClient = "KARKAS_SERVE_CLIENT";

}  // namespace kk::models
