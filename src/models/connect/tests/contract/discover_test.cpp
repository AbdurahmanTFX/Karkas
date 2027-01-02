#include <doctest/doctest.h>

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "kk/models/clients.hpp"
#include "kk/models/discover.hpp"
#include "kk/project/config.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/http.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("discover: detects API keys, local servers and MCP clients without network") {
  const test::OwnAgents on;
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

  models::DiscoverOptions opts;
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

  auto res = models::discover(opts);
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
  CHECK(models::mcp_client_from_info("claude-code") == "claude");
  CHECK(models::mcp_client_from_info("cursor-vscode") == "cursor");
  CHECK(models::mcp_client_from_info("Visual Studio Code") == "vscode");
  CHECK(models::mcp_client_from_info("codex-mcp-client") == "codex");
  CHECK(models::mcp_client_from_info("gemini-cli-mcp-client") == "gemini");
  CHECK(models::mcp_client_from_info("qwen-code-mcp-client") == "qwen");
  CHECK(models::mcp_client_from_info("Antigravity") == "agy");
  CHECK(models::mcp_client_from_info("some-inspector").empty());
  CHECK(models::mcp_client_name("agy") == "Antigravity");
  CHECK(models::mcp_client_name("my-client") == "my-client");

  project::ModelTier legacy{"mcp", "Antigravity", "", "", "auto", "", "agy"};
  CHECK(models::mcp_tier_model(legacy).empty());  // a display name written by ADR 0055, not a model
  CHECK(models::tier_display_model(legacy) == "Antigravity");
  CHECK(legacy.bound_client() == "agy");
  project::ModelTier with_model{"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};
  CHECK(models::mcp_tier_model(with_model) == "claude-sonnet-5-5");
  project::ModelTier any{"mcp", "", "", "", "auto", "", "generic"};
  CHECK(any.bound_client().empty());
  CHECK(models::tier_display_model(any) == "Any MCP client");
  project::ModelTier api{"openai_compat", "deepseek-chat"};
  CHECK(api.bound_client().empty());
  CHECK(models::mcp_tier_model(api) == "deepseek-chat");
}

#ifndef _WIN32
TEST_CASE("discover: a client on the command line names the models it can run (ADR 0109)") {
  test::TempDir tmp{"client_models"};
  const auto program = tmp.path() / "agy";
  models::DiscoverOptions opts;
  opts.home = tmp / "home";
  opts.find_exe = [&](const std::string& name) { return name == "agy" ? program.string() : std::string(); };
  const auto says = [&](const std::string& script) {
    test::write(program, "#!/bin/sh\n" + script);
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);
    return models::client_models("agy", opts);
  };
  auto r = says("[ \"$1\" = models ] || exit 1\necho 'Fetching available models...'\nprintf 'claude-opus-5-5-low\\tClaude Opus (Low)\\ngemini-pro\\tGemini\\n\\ngemini-pro\\tagain\\n'\n");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(*r == std::vector<std::string>{"claude-opus-5-5-low", "gemini-pro"});
  CHECK(models::known_client_models("agy", opts) == std::vector<std::string>{"claude-opus-5-5-low\tClaude Opus (Low)", "gemini-pro\tGemini"});
  CHECK_FALSE(says("echo 'please log in first'\n"));
  CHECK_FALSE(says("echo model\nexit 3\n"));
  CHECK(models::known_client_models("agy", opts).size() == 2);  // what it said last stays
  CHECK_FALSE(models::client_models("opencode", opts));  // not installed
  CHECK_FALSE(models::client_models("cursor", opts));    // has no such list
}
#endif
