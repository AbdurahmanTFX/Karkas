#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <random>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/hub.hpp"
#include "kk/llm/provider.hpp"

namespace kk::llm {

ContentBlock ContentBlock::make_text(std::string t, bool cache) {
  ContentBlock b;
  b.type = Type::Text;
  b.text = std::move(t);
  b.cache = cache;
  return b;
}

ContentBlock ContentBlock::make_tool_result(std::string id, std::string content, bool is_error) {
  ContentBlock b;
  b.type = Type::ToolResult;
  b.tool_use_id = std::move(id);
  b.text = std::move(content);
  b.is_error = is_error;
  return b;
}

Usage& Usage::operator+=(const Usage& o) {
  input_tokens += o.input_tokens;
  output_tokens += o.output_tokens;
  cache_write_tokens += o.cache_write_tokens;
  cache_write_1h_tokens += o.cache_write_1h_tokens;
  cache_read_tokens += o.cache_read_tokens;
  reasoning_tokens += o.reasoning_tokens;
  return *this;
}

std::string Response::text() const {
  std::string out;
  for (const auto& b : content) {
    if (b.type == ContentBlock::Type::Text) {
      if (!out.empty()) out += "\n";
      out += b.text;
    }
  }
  return out;
}

std::vector<const ContentBlock*> Response::tool_uses() const {
  std::vector<const ContentBlock*> out;
  for (const auto& b : content) {
    if (b.type == ContentBlock::Type::ToolUse) out.push_back(&b);
  }
  return out;
}

kk::Result<HttpResponse> with_retries(const RetryPolicy& policy, const std::function<kk::Result<HttpResponse>()>& call,
                                      int* attempts) {
  static thread_local std::mt19937 rng{std::random_device{}()};
  kk::Result<HttpResponse> r = kk::fail("http", "no attempt made");
  for (int attempt = 1; attempt <= policy.max_attempts; ++attempt) {
    if (attempts != nullptr) *attempts = attempt;
    r = call();
    bool retryable = (!r && r.error().code == "http") || (r && (r->status == 429 || (r->status >= 500 && r->status <= 599)));
    if (!retryable || attempt == policy.max_attempts || core::cancelled()) return r;
    std::chrono::milliseconds delay = policy.base_delay * (1LL << (attempt - 1));
    delay = std::min(delay, policy.max_delay);
    if (r) {
      auto it = r->headers.find("retry-after");
      if (it != r->headers.end()) {
        double secs = 0;
        auto [p, ec] = std::from_chars(it->second.data(), it->second.data() + it->second.size(), secs);
        if (ec == std::errc()) {
          delay = std::min(std::chrono::milliseconds(static_cast<long long>(secs * 1000.0)), policy.max_retry_after);
        }
      }
    }
    if (policy.jitter) delay += std::chrono::milliseconds(std::uniform_int_distribution<int>(0, 250)(rng));
    spdlog::warn("llm: {} (attempt {}/{}), retrying in {} ms", r ? fmt::format("HTTP {}", r->status) : r.error().message,
                 attempt, policy.max_attempts, delay.count());
    if (policy.sleep) {
      policy.sleep(delay);
    } else {
      // In slices: a stopped agent does not sit out a long back-off (ADR 0019).
      auto until = std::chrono::steady_clock::now() + delay;
      while (std::chrono::steady_clock::now() < until && !core::cancelled()) {
        std::this_thread::sleep_for(std::min<std::chrono::steady_clock::duration>(std::chrono::milliseconds(100),
                                                                                 until - std::chrono::steady_clock::now()));
      }
    }
    if (core::cancelled()) return kk::fail("cancelled", "stopped by the user");
  }
  return r;
}

bool supports_default_fallback(std::string_view model) {
  return model.starts_with("claude-opus-5") || model.starts_with("claude-sonnet-5-5") ||
         model.starts_with("claude-fable-5");
}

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
