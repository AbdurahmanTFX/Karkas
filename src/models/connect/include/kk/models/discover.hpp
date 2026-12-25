#pragma once
// What is there on this machine: API keys, local LLM servers, installed MCP clients (docs/adr/0055).
// API keys are never read into configs or logs: only environment variable names are stored (ADR 0011).
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/http.hpp"

namespace kk::models {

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

// Scans environment variables, local LLM servers, and installed MCP clients.
DiscoveryResult discover(const DiscoverOptions& opts = {});

// Only the MCP clients of discover() (no network): which are installed and connected to opts.project_root.
std::vector<DiscoveredClient> discover_clients(const DiscoverOptions& opts = {});

// True when `base_url` points to localhost / loopback (no API key required).
bool is_local_url(std::string_view base_url);

// Queries live models from a server (Ollama /api/tags or OpenAI-compatible /v1/models).
Result<std::vector<std::string>> fetch_models(std::string_view base_url, std::string_view api_key_env,
                                                  IHttpTransport& http, int timeout_ms = 1500,
                                                  const std::function<std::optional<std::string>(std::string_view)>& get_env = {});

// The models a command-line client says it can run (`agy models`, `opencode models`); an error for a client that has no such list, is not
// installed or does not answer in time. It asks its own server, no model runs.
Result<std::vector<std::string>> client_models(std::string_view client, const DiscoverOptions& opts = {});

}  // namespace kk::models
