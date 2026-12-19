#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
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

TEST_CASE("llm: list prices by the name a client gives its model, and the model a client runs (ADR 0090)") {
  for (const char* name : {"Gemini Helium (High)", "gemini-helium-high", "gemini-helium"}) {
    auto p = llm::list_price(name);
    REQUIRE_MESSAGE(p, name);
    CHECK(p->input == doctest::Approx(1.5));
    CHECK(p->output == doctest::Approx(7.5));
    CHECK(p->cache_read == doctest::Approx(0.075));
  }
  REQUIRE(llm::list_price("Gemini Neon (XHigh)"));
  CHECK(llm::list_price("Gemini Neon (XHigh)")->input == llm::list_price("gemini-4-neon-low")->input);
  REQUIRE(llm::list_price("Claude Opus 5.5 (High)"));
  CHECK(llm::list_price("Claude Opus 5.5 (High)")->output == llm::list_price("claude-opus-5-5")->output);
  CHECK_FALSE(llm::list_price("Orchestrator (Neon)"));
  CHECK_FALSE(llm::list_price("Antigravity"));
  CHECK_FALSE(llm::list_price(""));

  test::TempDir home{"agy_home"};
  llm::DiscoverOptions opts;
  opts.home = home.path();
  CHECK(llm::client_model("agy", opts).empty());
  test::write(home / ".gemini/antigravity-cli/settings.json", R"J({"colorScheme": "dark", "model": "Gemini Helium (High)"})J");
  CHECK(llm::client_model("agy", opts) == "Gemini Helium (High)");
  CHECK(llm::client_model("cursor", opts).empty());
  CHECK(llm::client_model("codex", opts).empty());
  test::write(home / ".codex/config.toml", "# model = \"old\"\nmodel = \"gpt-5.5\"\n[profiles.x]\nmodel = \"other\"\n");
  CHECK(llm::client_model("codex", opts) == "gpt-5.5");
}
