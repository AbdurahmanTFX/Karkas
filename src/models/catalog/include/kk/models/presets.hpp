#pragma once
// The catalog of the API providers Karkas knows (cloud and local), and the list prices of the models.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/config.hpp"

namespace kk::models {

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

// Built-in catalog of supported API providers (cloud and local).
const std::vector<ProviderPreset>& provider_presets();
const ProviderPreset* find_provider_preset(std::string_view id);

// The vendor's list price of a model as a client names it ("Gemini Helium (High)", "gemini-4-neon-high",
// "claude-opus-5-5"): its effort does not matter. nullopt when Karkas does not know it (docs/adr/0090).
std::optional<project::Price> list_price(std::string_view model);

}  // namespace kk::models
