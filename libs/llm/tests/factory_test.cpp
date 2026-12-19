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

TEST_CASE("llm: provider factory and fallback families") {
  core::Config cfg;
  Capture cap;
  auto bad = llm::make_provider(tier("anthropic", "", ""), cfg, cap);
  CHECK_FALSE(bad);
  auto unknown = llm::make_provider(tier("gemini", "x", ""), cfg, cap);
  CHECK_FALSE(unknown);
  auto local = llm::make_provider(tier("openai_compat", "qwen", "http://localhost:11434/v1"), cfg, cap);
  REQUIRE(local);
  CHECK((*local)->name() == "openai_compat");
  CHECK(llm::supports_default_fallback("claude-opus-5-5"));
  CHECK(llm::supports_default_fallback("claude-sonnet-5-5"));
  CHECK_FALSE(llm::supports_default_fallback("claude-haiku-5-5"));
}
