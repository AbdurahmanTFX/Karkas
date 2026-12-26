#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <thread>

#include "kk/models/clients.hpp"
#include "kk/models/presets.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("llm: list prices by the name a client gives its model, and the model a client runs (ADR 0090)") {
  for (const char* name : {"Gemini Helium (High)", "gemini-helium-high", "gemini-helium"}) {
    auto p = models::list_price(name);
    REQUIRE_MESSAGE(p, name);
    CHECK(p->input == doctest::Approx(1.5));
    CHECK(p->output == doctest::Approx(7.5));
    CHECK(p->cache_read == doctest::Approx(0.075));
  }
  REQUIRE(models::list_price("Gemini Neon (XHigh)"));
  CHECK(models::list_price("Gemini Neon (XHigh)")->input == models::list_price("gemini-4-neon-low")->input);
  REQUIRE(models::list_price("Claude Opus 5.5 (High)"));
  CHECK(models::list_price("Claude Opus 5.5 (High)")->output == models::list_price("claude-opus-5-5")->output);
  CHECK_FALSE(models::list_price("Orchestrator (Neon)"));
  CHECK_FALSE(models::list_price("Antigravity"));
  CHECK_FALSE(models::list_price(""));

  test::TempDir home{"agy_home"};
  models::DiscoverOptions opts;
  opts.home = home.path();
  CHECK(models::client_model("agy", opts).empty());
  test::write(home / ".gemini/antigravity-cli/settings.json", R"J({"colorScheme": "dark", "model": "Gemini Helium (High)"})J");
  CHECK(models::client_model("agy", opts) == "Gemini Helium (High)");
  CHECK(models::client_model("cursor", opts).empty());
  CHECK(models::client_model("codex", opts).empty());
  test::write(home / ".codex/config.toml", "# model = \"old\"\nmodel = \"gpt-5.5\"\n[profiles.x]\nmodel = \"other\"\n");
  CHECK(models::client_model("codex", opts) == "gpt-5.5");
}

TEST_CASE("llm: how much a model can be asked to think depends on who runs it (ADR 0109)") {
  project::ModelTier t;
  t.provider = "anthropic";
  CHECK(models::effort_levels(t) == std::vector<std::string>{"low", "medium", "high", "xhigh", "max"});
  t.provider = "openai_compat";
  CHECK(models::effort_levels(t).front() == "none");
  t.provider = "mcp";
  CHECK(models::effort_levels(t) == models::client_effort_levels("claude"));  // any client
  t.mcp_client = "codex";
  CHECK(models::effort_levels(t) == std::vector<std::string>{"minimal", "low", "medium", "high", "xhigh"});
  t.mcp_client = "cursor";
  CHECK(models::effort_levels(t).empty());
}

TEST_CASE("llm: the models of an AI by the names people use, one for all that differ in their thinking alone (ADR 0109)") {
  test::TempDir home{"offers"};
  models::DiscoverOptions opts;
  opts.home = home.path();
  project::ModelTier t;
  t.provider = "mcp";
  t.mcp_client = "claude";
  auto claude = models::model_offers(t, {}, opts);
  REQUIRE(claude.size() >= 3);
  CHECK(claude[0].model == "haiku");
  CHECK(claude[1].name == "Sonnet");
  CHECK(claude[2].efforts.empty());  // as the client takes them

  for (const char* client : {"codex", "gemini"}) {
    t.mcp_client = client;
    CHECK_MESSAGE(models::model_offers(t, {}, opts).size() >= 3, client);
  }

  t.mcp_client = "agy";
  CHECK(models::model_offers(t, {}, opts).empty());  // never asked
  test::write(models::known_models_file("agy", opts),
              "gemini-4-neon-high\tGemini Neon (High)\ngemini-4-neon-low\tGemini Neon (Low)\ngemini-4-neon-medium\tGemini Neon (Medium)\n"
              "gemini-4-carbon-high\tGemini Carbon (High)\ngemini-4-carbon-xhigh\tGemini Carbon (XHigh)\ngemini-pro-orchestrator\n");
  const auto offers = models::model_offers(t, {}, opts);
  REQUIRE(offers.size() == 3);
  CHECK(offers[0].name == "Gemini Neon");
  CHECK(offers[0].model == "gemini-4-neon-medium");
  CHECK(offers[0].efforts == std::vector<std::string>{"low", "medium", "high"});
  CHECK(offers[1].model == "gemini-4-carbon-high");  // no medium: the nearest to it
  CHECK(offers[2].name == "gemini-pro-orchestrator");
  CHECK(offers[2].efforts.empty());
  CHECK(models::offered_name(offers, "gemini-4-neon-high") == "Gemini Neon");
  CHECK(models::offered_name(offers, "gemini-pro-orchestrator") == "gemini-pro-orchestrator");
  CHECK(models::offered_name(offers, "gpt-5").empty());

  const auto known = models::known_client_models("agy", opts);
  CHECK(models::model_that_thinks("gemini-4-neon-medium", "high", known) == "gemini-4-neon-high");
  CHECK(models::model_that_thinks("gemini-4-neon-medium", "max", known) == "gemini-4-neon-high");  // the most it has
  CHECK(models::model_that_thinks("gemini-4-carbon-high", "low", known) == "gemini-4-carbon-high");  // the least it has
  CHECK(models::model_that_thinks("gemini-4-neon-medium", "", known) == "gemini-4-neon-medium");
  CHECK(models::model_that_thinks("gemini-pro-orchestrator", "high", known) == "gemini-pro-orchestrator");
  CHECK(models::model_that_thinks("gemini-4-neon-medium", "high", {}) == "gemini-4-neon-medium");  // nothing is known
  CHECK(models::names_its_effort("gemini-4-neon-high", known));
  CHECK_FALSE(models::names_its_effort("gemini-pro-orchestrator", known));

  t.provider = "anthropic";
  t.mcp_client.clear();
  t.model = "claude-opus-4-8";  // an older one: it is still the project's own
  const auto api = models::model_offers(t, {}, opts);
  CHECK(models::offered_name(api, "claude-sonnet-5-5") == "Sonnet 5.5");
  CHECK(models::offered_name(api, "claude-opus-4-8") == "Opus 4.8");
  CHECK(std::ranges::count(api, "claude-sonnet-5-5", &models::ModelOffer::model) == 1);
  t.model = "claude-3-5-haiku-20241022";
  CHECK(models::offered_name(models::model_offers(t, {}, opts), t.model) == "3.5 Haiku");
  t.model = "my-proxy/claude";  // no name of Anthropic: as it is
  CHECK(models::offered_name(models::model_offers(t, {}, opts), t.model) == "my-proxy/claude");
  t.model.clear();
  t.provider = "openai_compat";
  t.base_url = "https://generativelanguage.googleapis.com/v1beta/openai";
  for (const auto& o : models::model_offers(t, {}, opts)) CHECK_MESSAGE(models::list_price(o.model), o.model);
  t.base_url = "http://127.0.0.1:1/v1";
  CHECK(models::model_offers(t, {}, opts).empty());  // a server nobody knows
}
