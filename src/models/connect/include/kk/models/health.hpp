#pragma once
// Whether the agents of a project have the models they will use, and who serves their turns (docs/adr/0056, 0075).
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/models/clients.hpp"
#include "kk/models/discover.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

// Health summary of a project's configured AI setup (for status bar, CLI, and first-run wizard).
// It checks what the agents will actually use: the tiers named by [roles], [levels], [blocks] and the
// routing of the workers (cheap / medium / strong), not every [models.*] entry (ADR 0056).
struct AiHealth {
  // Most serious first: of several problems the first in this order sets the state.
  // BadKeyVariable: an api_key_env of karkas.toml is no variable name, often the key itself (ADR 0057).
  // HubLogin: a tier on Karkas AI without a login or without a Hub address (docs/adr/0062).
  enum class State { Ready, NoModels, BadKeyVariable, MissingKey, HubLogin, LocalUnreachable, UndefinedTier, McpNoClient };
  State state = State::Ready;
  std::string summary;
  std::string detail;
  std::string missing_env;
  std::string unreachable_url;
  std::string undefined_tier;      // UndefinedTier: a tier that is used but has no [models.<tier>]
  std::string unconnected_client;  // McpNoClient: the client of a used MCP tier that has no karkas entry
  std::string bad_key_tier;        // BadKeyVariable: the tier whose api_key_env was not taken
  bool key_in_file = false;        // BadKeyVariable: it looked like the API key itself
  std::vector<std::string> issues;  // every problem found, one line each (the first is `detail`)
};
AiHealth check_ai_health(const project::Config& cfg, const DiscoverOptions& opts = {});

// Who Karkas starts by itself for the waiting turns of its agents ([agents] launch, docs/adr/0075, 0076): what the
// config names ("claude", "codex", "gemini", "custom"); for "auto" the word "auto" when a client of the project can be
// started here (launch_clients), each turn then gets its own client. "" = none is started: the user wrote "off", no
// client can be started here, or this process was started by an MCP client (kServedByClient in its environment: that
// client serves the turns).
std::string resolve_launch(const project::Config& cfg, const DiscoverOptions& opts = {});

// The clients Karkas can start headless for its agents' turns here (ADR 0076), in the order a turn meant for any
// client takes them: the clients connected to the project that have a headless mode and are installed (Antigravity
// `agy -p`, Codex, Gemini CLI, Qwen Code, OpenCode), then Claude Code when it is installed and is the project's client
// (connected, chosen, a tier bound to it) or no other client is connected. Their ids.
std::vector<std::string> launch_clients(const project::Config& cfg, const DiscoverOptions& opts = {});

// Who starts for a turn meant for `turn_client` ("" = any client) among `ready` (launch_clients): that client when it
// is ready, for any client the first ready one; "" = none can be started for it here (Cursor, a client not installed).
std::string launch_client_for(std::string_view turn_client, const std::vector<std::string>& ready);

// Serializes discovery + optional project status to pretty JSON (for `karkas ai --json`).
std::string discovery_to_json(const DiscoveryResult& res, const std::filesystem::path& project_root = {},
                              const project::Config* cfg = nullptr, const AiHealth* health = nullptr);

}  // namespace kk::models
