#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/clients.hpp"
#include "kk/llm/connect_api.hpp"
#include "kk/llm/connect_client.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/health.hpp"
#include "kk/llm/presets.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/llm/mcp_queue.hpp"
#include "kk/llm/turn_json.hpp"
#include "kk/llm/factory.hpp"
#include "kk/llm/provider.hpp"
#include "kk/test/support.hpp"
#include "kk/test/http.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;
#include "kk/llm/hub.hpp"

TEST_CASE("discover: a key pasted as api_key_env is reported and stops its tier, without being repeated (ADR 0057)") {
  core::Config cfg;
  auto r = core::apply_config_text(cfg,
                                   "[models.strong]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\n"
                                   "base_url = \"https://api.deepseek.com/v1\"\napi_key_env = \"sk-live0123456789abcdef\"\n",
                                   "karkas.toml");
  REQUIRE(r);
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::BadKeyVariable);
  CHECK(h.key_in_file);
  CHECK(h.bad_key_tier == "strong");
  CHECK(h.summary == "API key in karkas.toml");
  for (const auto& i : h.issues) CHECK_FALSE(core::contains(i, "live0123"));

  FakeGetTransport http;
  auto p = llm::make_provider(*cfg.tier("strong"), cfg, http);
  REQUIRE_FALSE(p);
  CHECK(core::contains(p.error().message, "API key itself"));
  CHECK_FALSE(core::contains(p.error().message, "live0123"));
}
