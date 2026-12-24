#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/health.hpp"
#include "kk/models/hub.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("hub: a tier on Karkas AI without a login is a health problem, never a missing key") {
  test::TempDir tmp{"hub_health"};
  models::DiscoverOptions opts;
  opts.probe_local = false;
  opts.config_home = tmp.path();
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  project::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"karkas_ai", "schema"};
  auto unavailable = models::check_ai_health(cfg, opts);
  CHECK(unavailable.state == models::AiHealth::State::HubLogin);
  REQUIRE_FALSE(unavailable.issues.empty());
  CHECK(base::contains(unavailable.issues[0], "not available yet"));
  cfg.hub_url = "https://hub.test";
  auto h = models::check_ai_health(cfg, opts);
  CHECK(h.state == models::AiHealth::State::HubLogin);
  CHECK(h.summary == "Karkas AI: not logged in");
  REQUIRE(models::save_credentials({"https://hub.test", "tok", "", 0, "ann"}, tmp.path() / "karkas" / "credentials.json"));
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);
  CHECK(project::ModelTier{"karkas_ai", "schema"}.key_env().empty());
}
