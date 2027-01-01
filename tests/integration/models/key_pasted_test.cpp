#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/factory.hpp"
#include "kk/models/health.hpp"
#include "kk/project/config.hpp"
#include "kk/test/http.hpp"
#include "kk/test/own_agents.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("discover: a key pasted as api_key_env is reported and stops its tier, without being repeated (ADR 0057)") {
  const test::OwnAgents on;  // else no model with a key is looked at (docs/adr/0128)
  project::Config cfg;
  auto r = project::apply_config_text(cfg,
                                   "[models.strong]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\n"
                                   "base_url = \"https://api.deepseek.com/v1\"\napi_key_env = \"sk-live0123456789abcdef\"\n",
                                   "karkas.toml");
  REQUIRE(r);
  models::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };
  auto h = models::check_ai_health(cfg, opts);
  CHECK(h.state == models::AiHealth::State::BadKeyVariable);
  CHECK(h.key_in_file);
  CHECK(h.bad_key_tier == "strong");
  CHECK(h.summary == "API key in karkas.toml");
  for (const auto& i : h.issues) CHECK_FALSE(base::contains(i, "live0123"));

  FakeGetTransport http;
  auto p = models::make_provider(*cfg.tier("strong"), cfg, http);
  REQUIRE_FALSE(p);
  CHECK(base::contains(p.error().message, "API key itself"));
  CHECK_FALSE(base::contains(p.error().message, "live0123"));
}
