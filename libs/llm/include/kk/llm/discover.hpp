#pragma once
// Automatic discovery of AI providers (API keys, local LLM servers, MCP clients)
// and one-step connection to a Karkas project (docs/adr/0055).
// API keys are never read into configs or logs: only environment variable names are stored (ADR 0011).
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/llm/http.hpp"

namespace kk::llm {

struct PresetTier {
  std::string model;
  double input_price = 0.0;   // USD per 1M tokens (0 = local or unknown)
  double output_price = 0.0;
  double cache_read = -1.0;   // < 0 = default multiplier
};

struct ProviderPreset {
  std::string id;          // "anthropic", "openai", "deepseek", "openrouter", "gemini", "groq", "mistral", "xai", "ollama", ...
  std::string name;        // Display name: "DeepSeek", "Ollama (local)", ...
  std::string provider;    // "anthropic" | "openai_compat"
  std::string base_url;    // "" for anthropic default
  std::string api_key_env; // primary env var name ("" for local servers)
  std::vector<std::string> alt_key_envs;  // alternative env vars (e.g. GOOGLE_API_KEY for gemini)
  bool local = false;
  std::string probe_url;   // local health/models URL (e.g. "http://127.0.0.1:11434/api/tags")
  std::string probe_kind;  // "ollama" | "openai"
  std::string binary;      // optional local binary name (e.g. "ollama", "lms", "llama-server")
  PresetTier strong;
  PresetTier medium;
  PresetTier cheap;
  std::vector<std::string> suggested_models;
};

struct DiscoveredApi {
  std::string preset_id;
  std::string name;
  std::string provider;     // "anthropic" | "openai_compat"
  std::string base_url;
  std::string api_key_env;  // env var name actually found (or preset default), "" for local
  bool local = false;
  bool ready = false;       // cloud: key set; local: server responded
  bool installed = false;   // local: binary or data dir found even if server is stopped
  std::string status;       // concise status text
  std::vector<std::string> models;  // live models from local server, or preset suggestions
  std::string default_strong;
  std::string default_medium;
  std::string default_cheap;
};

struct DiscoveredClient {
  std::string id;                   // "claude", "agy", "codex", "gemini", "cursor", "windsurf", "vscode", "opencode", "qwen", "goose", "generic"
  std::string name;
  std::string binary;               // full executable path if found on PATH
  std::filesystem::path config_path;
  bool found = false;
  bool connected = false;           // "karkas" MCP entry already present in config_path
  std::filesystem::path entry_path;  // the file that entry is in: config_path, or the client's own config of the user
  std::string dead_command;          // connected, but this program of the entry cannot be started (ADR 0084); "" = it can
  bool can_launch = false;          // supports headless launch in [agents] launch
  bool launch_experimental = false;
  std::string launch_mode;          // "claude", "agy", "codex", "gemini", "qwen", "opencode", ""
  std::string status;
  std::string manual_hint;
};

struct DiscoveryResult {
  std::vector<DiscoveredApi> apis;
  std::vector<DiscoveredClient> clients;

  // Best ready API provider for auto-configuration (cloud keys first, then running local server).
  [[nodiscard]] const DiscoveredApi* best_api() const;
  [[nodiscard]] const DiscoveredApi* find_api(std::string_view preset_id) const;
  [[nodiscard]] const DiscoveredClient* find_client(std::string_view client_id) const;
  [[nodiscard]] bool has_claude_code() const;
  [[nodiscard]] bool any_ready() const;
};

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

// Built-in catalog of supported API providers (cloud and local).
const std::vector<ProviderPreset>& provider_presets();
const ProviderPreset* find_provider_preset(std::string_view id);

// The vendor's list price of a model as a client names it ("Gemini Helium (High)", "gemini-4-neon-high",
// "claude-opus-5-5"): its effort does not matter. nullopt when Karkas does not know it (docs/adr/0090).
std::optional<core::Price> list_price(std::string_view model);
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
std::string mcp_tier_model(const core::ModelTier& tier);
// What a tier's runs are journaled and shown as: the model, or for an MCP tier without one the client's name.
std::string tier_display_model(const core::ModelTier& tier);

// Scans environment variables, local LLM servers, and installed MCP clients.
DiscoveryResult discover(const DiscoverOptions& opts = {});
// Only the MCP clients of discover() (no network): which are installed and connected to opts.project_root.
std::vector<DiscoveredClient> discover_clients(const DiscoverOptions& opts = {});

// True when `base_url` points to localhost / loopback (no API key required).
bool is_local_url(std::string_view base_url);

// Queries live models from a server (Ollama /api/tags or OpenAI-compatible /v1/models).
kk::Result<std::vector<std::string>> fetch_models(std::string_view base_url, std::string_view api_key_env,
                                                  IHttpTransport& http, int timeout_ms = 1500,
                                                  const std::function<std::optional<std::string>(std::string_view)>& get_env = {});

// Picks strong/medium/cheap models from a live local model list (prefers coding/chat over embedding models).
struct TierPick {
  std::string strong;
  std::string medium;
  std::string cheap;
};
TierPick pick_local_tiers(const std::vector<std::string>& models, const std::string& fallback = {});

// Writes [models.strong/medium/cheap], known [prices], and [agents] mode = "api" into <project_root>/karkas.toml.
// Also resets stale base_url/api_key_env keys when switching providers.
kk::Result<std::string> apply_api_preset(const std::filesystem::path& project_root, const DiscoveredApi& api,
                                         const std::string& strong_model = {}, const std::string& medium_model = {},
                                         const std::string& cheap_model = {});

// Adds or updates a single named API tier [models.<tier_name>] in <project_root>/karkas.toml without
// touching other tiers or [agents] mode (so multiple API and MCP providers can be combined per level).
kk::Result<std::string> add_api_tier(const std::filesystem::path& project_root, const std::string& tier_name,
                                     const DiscoveredApi& api, const std::string& model = {});

// Builds an API preset entry from the catalog (for manual `karkas ai use <id>` even when env key is not yet set).
std::optional<DiscoveredApi> api_from_preset(std::string_view preset_id);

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
kk::Result<McpConnectResult> connect_mcp_client(const std::filesystem::path& project_root, std::string_view client_id,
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
// The program of a client: in PATH, or where npm, fnm and the clients' installers put it (core::find_installed).
std::string find_client_program(const std::string& name, const DiscoverOptions& opts = {});

struct McpDisconnectResult {
  std::filesystem::path config_file;  // the client's file that lost its karkas server ("" when none did)
  std::string tier_name;              // [models.<tier_name>] removed
  std::vector<std::string> unpinned;  // the pins that named it, as "<section>.<key>" ("mcp.roles.architect")
  std::string summary;
  std::string next_step;  // what is left to the user: a karkas server the client registered itself
};

// The model Claude Code starts the chats of a project with ("sonnet", "opus", a full id; "" = the user's own), in its
// .claude/settings.json (docs/adr/0088). /model changes it in a chat.
kk::VoidResult set_claude_chat_model(const std::filesystem::path& project_root, const std::string& model);

// Undoes connect_mcp_client: the karkas server leaves `client_id`'s configuration file (a global one keeps an entry
// that serves another project), and [models.mcp_<client_id>] leaves karkas.toml together with the roles, levels and
// blocks of both modes that named it, so no turn waits for a client that is gone; [agents] launch and client that
// named the client go back to their defaults. A registration the client wrote itself (`claude mcp add`, ...) is left:
// next_step names how to remove it.
kk::Result<McpDisconnectResult> disconnect_mcp_client(const std::filesystem::path& project_root, std::string_view client_id,
                                                      const DiscoverOptions& env = {});

struct ApiDisconnectResult {
  std::vector<std::string> tiers;     // [models.<tier>] removed, sorted
  std::vector<std::string> unpinned;  // the pins that named them, as "<section>.<key>" ("roles.architect")
  std::string summary;
  std::string next_step;  // what is left to the user: a routing that still names a removed tier
};

// Undoes apply_api_preset and add_api_tier: every [models.*] of `api`'s provider and server (its host; Anthropic's
// own API: no base_url) leaves karkas.toml together with the roles, levels and blocks of both modes that named it.
// Fails when the project has no tier of it.
kk::Result<ApiDisconnectResult> disconnect_api(const std::filesystem::path& project_root, const DiscoveredApi& api);

// Returns a ready-to-paste generic MCP JSON snippet for <project_root>.
std::string generic_mcp_snippet(const std::filesystem::path& project_root,
                                const std::function<std::string(const std::string&)>& find_exe = {});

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

AiHealth check_ai_health(const core::Config& cfg, const DiscoverOptions& opts = {});

// Who Karkas starts by itself for the waiting turns of its agents ([agents] launch, docs/adr/0075, 0076): what the
// config names ("claude", "codex", "gemini", "custom"); for "auto" the word "auto" when a client of the project can be
// started here (launch_clients), each turn then gets its own client. "" = none is started: the user wrote "off", no
// client can be started here, or this process was started by an MCP client (kServedByClient in its environment: that
// client serves the turns).
std::string resolve_launch(const core::Config& cfg, const DiscoverOptions& opts = {});
// The clients Karkas can start headless for its agents' turns here (ADR 0076), in the order a turn meant for any
// client takes them: the clients connected to the project that have a headless mode and are installed (Antigravity
// `agy -p`, Codex, Gemini CLI, Qwen Code, OpenCode), then Claude Code when it is installed and is the project's client
// (connected, chosen, a tier bound to it) or no other client is connected. Their ids.
std::vector<std::string> launch_clients(const core::Config& cfg, const DiscoverOptions& opts = {});
// Who starts for a turn meant for `turn_client` ("" = any client) among `ready` (launch_clients): that client when it
// is ready, for any client the first ready one; "" = none can be started for it here (Cursor, a client not installed).
std::string launch_client_for(std::string_view turn_client, const std::vector<std::string>& ready);
// The variable `karkas mcp` sets for the engines it starts.
inline constexpr const char* kServedByClient = "KARKAS_SERVED_BY_CLIENT";
// In the environment of a headless session Karkas starts: the project whose turns it serves, and the client it is. A
// `karkas mcp` with them serves that project and only the agents' turns, whatever project the client's own config names
// (Antigravity reads only the user's config, which holds one karkas for all projects; docs/adr/0090).
inline constexpr const char* kServeProject = "KARKAS_SERVE_PROJECT";
inline constexpr const char* kServeClient = "KARKAS_SERVE_CLIENT";

// Serializes discovery + optional project status to pretty JSON (for `karkas ai --json`).
std::string discovery_to_json(const DiscoveryResult& res, const std::filesystem::path& project_root = {},
                              const core::Config* cfg = nullptr, const AiHealth* health = nullptr);

}  // namespace kk::llm
