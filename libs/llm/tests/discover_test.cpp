#include <doctest/doctest.h>

#include <filesystem>
#include <map>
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

TEST_CASE("discover: detects API keys, local servers and MCP clients without network") {
  test::TempDir tmp{"disc"};
  auto home = tmp.path() / "home";
  auto cfg_home = tmp.path() / "cfg";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(home / ".cursor");
  std::filesystem::create_directories(proj);

  FakeGetTransport http;
  http.responses["http://127.0.0.1:11434/api/tags"] = {
      200, {}, R"({"models":[{"name":"nomic-embed-text"},{"name":"qwen2.5-coder:7b"},{"name":"qwen2.5-coder:32b"}]})"};
  http.responses["http://127.0.0.1:1234/v1/models"] = {
      200, {}, R"({"data":[{"id":"deepseek-r1-distill-qwen-14b"}]})"};

  std::map<std::string, std::string> env = {{"DEEPSEEK_API_KEY", "sk-fake"}, {"GOOGLE_API_KEY", "gk-fake"}};
  std::map<std::string, std::string> exes = {{"ollama", "/usr/bin/ollama"}, {"agy", "/usr/bin/agy"}};

  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.http = &http;
  opts.home = home;
  opts.config_home = cfg_home;
  opts.get_env = [&](std::string_view k) -> std::optional<std::string> {
    auto it = env.find(std::string(k));
    return it == env.end() ? std::nullopt : std::optional<std::string>(it->second);
  };
  opts.find_exe = [&](const std::string& name) -> std::string {
    auto it = exes.find(name);
    return it == exes.end() ? "" : it->second;
  };

  auto res = llm::discover(opts);
  CHECK_FALSE(res.has_claude_code());
  REQUIRE(res.best_api() != nullptr);
  CHECK(res.best_api()->preset_id == "deepseek");  // cloud key takes priority over local
  CHECK(res.best_api()->ready);
  CHECK(res.best_api()->api_key_env == "DEEPSEEK_API_KEY");

  const auto* gemini = res.find_api("gemini");
  REQUIRE(gemini != nullptr);
  CHECK(gemini->ready);
  CHECK(gemini->api_key_env == "GOOGLE_API_KEY");  // alternate env var matched

  const auto* ollama = res.find_api("ollama");
  REQUIRE(ollama != nullptr);
  CHECK(ollama->ready);
  CHECK(ollama->models.size() == 3);
  CHECK(ollama->default_strong == "qwen2.5-coder:32b");  // ignores nomic-embed-text, picks largest coder
  CHECK(ollama->default_cheap == "qwen2.5-coder:7b");

  const auto* lms = res.find_api("lmstudio");
  REQUIRE(lms != nullptr);
  CHECK(lms->ready);
  CHECK(lms->default_strong == "deepseek-r1-distill-qwen-14b");

  const auto* agy = res.find_client("agy");
  REQUIRE(agy != nullptr);
  CHECK(agy->found);
  CHECK(agy->binary == "/usr/bin/agy");

  const auto* cursor = res.find_client("cursor");
  REQUIRE(cursor != nullptr);
  CHECK(cursor->found);  // found via ~/.cursor directory
  CHECK_FALSE(cursor->connected);

  const auto* claude = res.find_client("claude");
  REQUIRE(claude != nullptr);
  CHECK_FALSE(claude->found);
}

TEST_CASE("discover: MCP client ids from clientInfo, display names and the model of an MCP tier (ADR 0056)") {
  CHECK(llm::mcp_client_from_info("claude-code") == "claude");
  CHECK(llm::mcp_client_from_info("cursor-vscode") == "cursor");
  CHECK(llm::mcp_client_from_info("Visual Studio Code") == "vscode");
  CHECK(llm::mcp_client_from_info("codex-mcp-client") == "codex");
  CHECK(llm::mcp_client_from_info("gemini-cli-mcp-client") == "gemini");
  CHECK(llm::mcp_client_from_info("qwen-code-mcp-client") == "qwen");
  CHECK(llm::mcp_client_from_info("Antigravity") == "agy");
  CHECK(llm::mcp_client_from_info("some-inspector").empty());
  CHECK(llm::mcp_client_name("agy") == "Antigravity");
  CHECK(llm::mcp_client_name("my-client") == "my-client");

  core::ModelTier legacy{"mcp", "Antigravity", "", "", "auto", "", "agy"};
  CHECK(llm::mcp_tier_model(legacy).empty());  // a display name written by ADR 0055, not a model
  CHECK(llm::tier_display_model(legacy) == "Antigravity");
  CHECK(legacy.bound_client() == "agy");
  core::ModelTier with_model{"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};
  CHECK(llm::mcp_tier_model(with_model) == "claude-sonnet-5-5");
  core::ModelTier any{"mcp", "", "", "", "auto", "", "generic"};
  CHECK(any.bound_client().empty());
  CHECK(llm::tier_display_model(any) == "Any MCP client");
  core::ModelTier api{"openai_compat", "deepseek-chat"};
  CHECK(api.bound_client().empty());
  CHECK(llm::mcp_tier_model(api) == "deepseek-chat");
}
