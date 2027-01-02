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
  std::function<bool()> stop;          // asked before each server and while a client answers: yes ends the look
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

// How much a model can be asked to think (docs/adr/0109), least first: the levels the command line of a client takes, none where it has no
// such option ("" and "generic": any client, the levels most of them share)...
std::vector<std::string> client_effort_levels(std::string_view client);
// ... and those of an AI of the project: its client's, or what its API knows.
std::vector<std::string> effort_levels(const project::ModelTier& tier);

// The models an AI offers to choose from, by the names people use: "Gemini Neon" is one line for gemini-4-neon-low, -medium and -high.
struct ModelOffer {
  std::string model;                 // what to write down, "sonnet", "gemini-4-neon-medium"
  std::string name;                  // "Sonnet", "Gemini Neon"
  std::vector<std::string> efforts;  // how much it can be asked to think, where the model itself says so; else effort_levels()
};
// `client`: who answers for an MCP tier without a client of its own.
std::vector<ModelOffer> model_offers(const project::ModelTier& tier, std::string_view client = {}, const DiscoverOptions& opts = {});
// The name of a model of these, "" when none of them is it.
std::string offered_name(const std::vector<ModelOffer>& offers, std::string_view model);
// What a client that names its models said last ("<id><tab><name>", models::client_models), kept on this computer; none: it was never asked.
std::vector<std::string> known_client_models(std::string_view client, const DiscoverOptions& opts = {});
std::filesystem::path known_models_file(std::string_view client, const DiscoverOptions& opts = {});
// A model whose name holds how much it thinks ("gemini-4-neon-medium") with another level in it: the nearest of `known` that does not think
// more. The model as it is when its name says nothing of that, or nothing is known.
std::string model_that_thinks(const std::string& model, std::string_view effort, const std::vector<std::string>& known);
// Whether the name of the model says how much it thinks.
bool names_its_effort(std::string_view model, const std::vector<std::string>& known);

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
