#include "kk/llm/factory.hpp"

#include <cstdlib>
#include <fmt/format.h>
#include <memory>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/llm/http.hpp"
#include "kk/llm/hub.hpp"
#include "kk/llm/provider.hpp"
#include "kk/llm/types.hpp"

namespace kk::llm {

kk::Result<std::unique_ptr<IProvider>> make_provider(const core::ModelTier& tier, const core::Config& cfg,
                                                     IHttpTransport& http) {
  if (tier.model.empty()) return kk::fail("config", "model tier has no model name (set [models.<tier>] model)");
  // An api_key_env that was not taken (the key itself pasted there, ADR 0057): no silent fallback to another variable.
  if (!tier.key_env_error.empty()) return kk::fail("config", tier.key_env_error);
  if (tier.provider == "anthropic") {
    AnthropicOptions o;
    o.key_env = tier.key_env();
    if (const char* key = std::getenv(o.key_env.c_str())) o.api_key = key;
    if (!tier.base_url.empty()) o.base_url = tier.base_url;
    o.timeout_s = cfg.request_timeout_s;
    return std::unique_ptr<IProvider>(std::make_unique<AnthropicProvider>(http, o));
  }
  if (tier.provider == "openai_compat") {
    OpenAIOptions o;
    if (const char* key = std::getenv(tier.key_env().c_str())) o.api_key = key;
    if (!tier.base_url.empty()) o.base_url = tier.base_url;
    o.timeout_s = cfg.request_timeout_s;
    return std::unique_ptr<IProvider>(std::make_unique<OpenAICompatProvider>(http, o));
  }
  if (tier.provider == "karkas_ai") {  // docs/adr/0062: the login's token, never a key in a file
    HubOptions o;
    o.hub = cfg.hub_url;
    o.token = hub_token();
    o.timeout_s = cfg.request_timeout_s;
    if (const char* env = std::getenv("KARKAS_TOKEN"); env == nullptr || *env == '\0') o.credentials = credentials_path();
    if (o.hub.empty()) return kk::fail("config", kKarkasAiUnavailable);
    if (o.token.empty()) return kk::fail("hub", "Karkas AI: not logged in — run karkas login");
    return std::unique_ptr<IProvider>(std::make_unique<HubProvider>(http, o));
  }
  return kk::fail("config", fmt::format("unknown provider '{}' (anthropic | openai_compat | karkas_ai)", tier.provider));
}

}  // namespace kk::llm
