#include <doctest/doctest.h>

#include <chrono>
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

TEST_CASE("hub: a tier on Karkas AI without a login is a health problem, never a missing key") {
  test::TempDir tmp{"hub_health"};
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.config_home = tmp.path();
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  core::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"karkas_ai", "schema"};
  auto unavailable = llm::check_ai_health(cfg, opts);
  CHECK(unavailable.state == llm::AiHealth::State::HubLogin);
  REQUIRE_FALSE(unavailable.issues.empty());
  CHECK(core::contains(unavailable.issues[0], "not available yet"));
  cfg.hub_url = "https://hub.test";
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::HubLogin);
  CHECK(h.summary == "Karkas AI: not logged in");
  REQUIRE(llm::save_credentials({"https://hub.test", "tok", "", 0, "ann"}, tmp.path() / "karkas" / "credentials.json"));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(core::ModelTier{"karkas_ai", "schema"}.key_env().empty());
}
