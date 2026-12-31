#pragma once
// Karkas in the configuration of an MCP client: connected, repaired, taken out again (docs/adr/0055, 0084).
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/models/clients.hpp"

namespace kk::models {

struct McpConnectResult {
  std::filesystem::path config_file;
  std::string tier_name;  // [models.<tier_name>] created (e.g. "mcp_agy")
  std::string summary;
  std::string next_step;
};

// Registers `karkas mcp --project <project_root>` in `client_id`'s configuration file (merging existing entries)
// and creates a selectable [models.mcp_<client_id>] tier (provider = "mcp").
// When `switch_mode` is true, also switches [agents] mode = "mcp" and [agents] client; when false, leaves
// [agents] mode as-is so the MCP tier can be assigned to specific levels/blocks alongside API tiers.
Result<McpConnectResult> connect_mcp_client(const std::filesystem::path& project_root, std::string_view client_id,
                                                const DiscoverOptions& env = {}, bool switch_mode = true);

// A karkas entry of a client's config that could not start Karkas, and what was done about it.
struct McpRepair {
  std::string client;                  // "agy", "opencode", ...
  std::filesystem::path config_file;
  std::string was;                     // the program it named: "karkas" where PATH has none, a folder that is gone
  std::string now;                     // the karkas it names now
  std::string error;                   // why it could not be changed; "" = it was
};

// Puts the path of this Karkas into the entries connect_mcp_client wrote for this project whose program cannot be
// started (moved, deleted, or a bare name PATH does not have). The engine does it before it starts a client: such a
// client runs without Karkas's tools, ends without a word, and its turn would wait for mcp_wait_s (docs/adr/0084).
// Entries of other projects, entries without a project and everything else in the file stay.
std::vector<McpRepair> repair_mcp_entries(const std::filesystem::path& project_root, const DiscoverOptions& env = {});

struct McpDisconnectResult {
  std::filesystem::path config_file;  // the client's file that lost its karkas server ("" when none did)
  std::string tier_name;              // [models.<tier_name>] removed
  std::vector<std::string> unpinned;  // the pins that named it, as "<section>.<key>" ("mcp.roles.architect")
  std::string summary;
  std::string next_step;  // what is left to the user: a karkas server the client registered itself
};

// The model Claude Code starts the chats of a project with ("sonnet", "opus", a full id; "" = the user's own), in its
// .claude/settings.json (docs/adr/0088). /model changes it in a chat.
VoidResult set_claude_chat_model(const std::filesystem::path& project_root, const std::string& model);

// Undoes connect_mcp_client: the karkas server leaves `client_id`'s configuration file (a global one keeps an entry
// that serves another project), and [models.mcp_<client_id>] leaves karkas.toml together with the roles, levels and
// blocks of both modes that named it, so no turn waits for a client that is gone; [agents] launch and client that
// named the client go back to their defaults. A registration the client wrote itself (`claude mcp add`, ...) is left:
// next_step names how to remove it.
Result<McpDisconnectResult> disconnect_mcp_client(const std::filesystem::path& project_root, std::string_view client_id,
                                                      const DiscoverOptions& env = {});

// Whether the client keeps the project before each message by itself (docs/adr/0122): Claude Code with the hook Karkas gave it.
bool keeps_by_hook(const std::filesystem::path& project_root, std::string_view client_id);

// Returns a ready-to-paste generic MCP JSON snippet for <project_root>.
std::string generic_mcp_snippet(const std::filesystem::path& project_root,
                                const std::function<std::string(const std::string&)>& find_exe = {});

}  // namespace kk::models
