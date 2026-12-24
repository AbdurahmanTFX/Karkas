#include <doctest/doctest.h>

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
