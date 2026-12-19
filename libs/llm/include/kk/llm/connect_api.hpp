#pragma once
// The tiers of an API provider in karkas.toml: written by one step, taken out by one step (docs/adr/0055).
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/llm/discover.hpp"

namespace kk::llm {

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

}  // namespace kk::llm
