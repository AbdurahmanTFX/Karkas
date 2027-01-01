#include "kk/models/factory.hpp"

#include <cstdlib>
#include <fmt/format.h>
#include <memory>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/models/http.hpp"
#include "kk/models/hub.hpp"
#include "kk/models/provider.hpp"
#include "kk/models/types.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

Result<std::unique_ptr<IProvider>> make_provider(const project::ModelTier& tier, const project::Config& cfg,
                                                     IHttpTransport& http) {
  if (!project::own_agents_on()) return kk::fail("config", project::kOwnAgentsOff);  // the one door to a chosen AI (docs/adr/0128)
  if (tier.model.empty()) return kk::fail("config", "model tier has no model name (set [models.<tier>] model)");
  // An api_key_env that was not taken (the key itself pasted there, ADR 0057): no silent fallback to another variable.
  if (!tier.key_env_error.empty()) return kk::fail("config", tier.key_env_error);
  if (tier.provider == "anthropic") {
    AnthropicOptions o;
    o.key_env = tier.key_env();
    if (const char* key = std::getenv(o.key_env.c_str())) o.api_key = key;
    if (!tier.base_url.empty()) o.base_url = tier.base_url;
    o.timeout_s = cfg.request_timeout_s;
    return anthropic(http, std::move(o));
  }
  if (tier.provider == "openai_compat") {
    OpenAIOptions o;
    if (const char* key = std::getenv(tier.key_env().c_str())) o.api_key = key;
    if (!tier.base_url.empty()) o.base_url = tier.base_url;
    o.timeout_s = cfg.request_timeout_s;
    return openai_compatible(http, std::move(o));
  }
  if (tier.provider == "karkas_ai") {  // docs/adr/0062: the login's token, never a key in a file
    HubOptions o;
    o.hub = cfg.hub_url;
    o.token = hub_token();
    o.timeout_s = cfg.request_timeout_s;
    if (const char* env = std::getenv("KARKAS_TOKEN"); env == nullptr || *env == '\0') o.credentials = credentials_path();
    if (o.hub.empty()) return kk::fail("config", kKarkasAiUnavailable);
    if (o.token.empty()) return kk::fail("hub", "Karkas AI: not logged in — run karkas login");
    return karkas_ai(http, std::move(o));
  }
  return kk::fail("config", fmt::format("unknown provider '{}' (anthropic | openai_compat | karkas_ai)", tier.provider));
}

}  // namespace kk::models
