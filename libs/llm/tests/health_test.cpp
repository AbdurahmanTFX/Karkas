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

TEST_CASE("discover: check_ai_health reports NoModels, MissingKey, LocalUnreachable and Ready") {
  FakeGetTransport http;
  llm::DiscoverOptions opts;
  opts.http = &http;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };

  core::Config empty;
  CHECK(llm::check_ai_health(empty, opts).state == llm::AiHealth::State::NoModels);

  core::Config cloud;
  for (const char* t : {"strong", "medium", "cheap"}) {
    cloud.models[t] = {"openai_compat", "deepseek-chat", "https://api.deepseek.com/v1", "", "auto", "DEEPSEEK_API_KEY"};
  }
  auto h_miss = llm::check_ai_health(cloud, opts);
  CHECK(h_miss.state == llm::AiHealth::State::MissingKey);
  CHECK(h_miss.missing_env == "DEEPSEEK_API_KEY");
  CHECK(h_miss.issues.size() == 1);  // one line per variable, not per tier

  opts.get_env = [](std::string_view k) -> std::optional<std::string> {
    return k == "DEEPSEEK_API_KEY" ? std::optional<std::string>("sk-ok") : std::nullopt;
  };
  auto ready = llm::check_ai_health(cloud, opts);
  CHECK(ready.state == llm::AiHealth::State::Ready);
  CHECK(ready.summary == "API");

  core::Config local;
  for (const char* t : {"strong", "medium", "cheap"}) {
    local.models[t] = {"openai_compat", "qwen3-coder", "http://127.0.0.1:11434/v1", "", "auto", ""};
  }
  CHECK(llm::check_ai_health(local, opts).state == llm::AiHealth::State::LocalUnreachable);

  http.responses["http://127.0.0.1:11434/api/tags"] = {200, {}, R"({"models":[{"name":"qwen3-coder"}]})"};
  CHECK(llm::check_ai_health(local, opts).state == llm::AiHealth::State::Ready);

  // Per-tier MCP entry (provider = "mcp") is selectable alongside API tiers and requires no API key.
  core::Config mixed = cloud;
  mixed.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  mixed.levels[0] = "mcp_agy";
  CHECK(mixed.has_mcp_tier());
  CHECK(mixed.tier("mcp_agy")->key_env().empty());
  auto h_mixed = llm::check_ai_health(mixed, opts);
  CHECK(h_mixed.state == llm::AiHealth::State::Ready);
  CHECK(h_mixed.summary == "API + MCP");
}

TEST_CASE("discover: check_ai_health names the tiers the agents use but karkas.toml lacks (ADR 0056)") {
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };

  // Only a named tier was added ("+ Add"): the roles and the workers' routing still use strong / medium / cheap.
  core::Config cfg;
  cfg.models["deepseek"] = {"openai_compat", "deepseek-chat", "https://api.deepseek.com/v1", "", "auto", "DEEPSEEK_API_KEY"};
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::UndefinedTier);
  CHECK(h.summary == "no [models.cheap]");
  CHECK(core::contains(h.detail, "worker routing"));
  CHECK(h.issues.size() == 3);

  // Every role and the workers pinned to it: nothing else is needed.
  for (auto& [role, tier] : cfg.roles) tier = "deepseek";
  for (const char* role : {"integration_tester", "composer", "ask"}) cfg.roles[role] = "deepseek";
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  cfg.levels[1] = "missing";
  auto h2 = llm::check_ai_health(cfg, opts);
  CHECK(h2.state == llm::AiHealth::State::UndefinedTier);
  CHECK(core::contains(h2.detail, "level 1"));

  // Mode mcp with any client: tiers are hints, an undefined one is no problem.
  core::Config mcp;
  mcp.agents_mode = "mcp";
  CHECK(llm::check_ai_health(mcp, opts).state == llm::AiHealth::State::Ready);
}

TEST_CASE("discover: an MCP tier whose client has no karkas entry for the project is reported (ADR 0056)") {
  test::TempDir tmp{"health_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");

  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };

  core::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"anthropic", "claude-sonnet-5-5"};
  cfg.models["mcp_agy"] = {"mcp", "", "", "", "auto", "", "agy"};
  cfg.levels[1] = "mcp_agy";
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::McpNoClient);
  CHECK(h.unconnected_client == "agy");
  CHECK(h.summary == "Antigravity not connected");

  REQUIRE(llm::connect_mcp_client(proj, "agy", opts, false));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);

  // Antigravity's config is global: once it serves another project, this one is not connected any more.
  auto other = tmp.path() / "other";
  std::filesystem::create_directories(other);
  auto r = llm::connect_mcp_client(other, "agy", opts, false);
  REQUIRE(r);
  CHECK(core::contains(r->summary, "replaced the entry of " + core::normalize(proj).string()));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::McpNoClient);

  // Mode mcp without a launcher: some client must have karkas registered for the project.
  core::Config mcp;
  mcp.agents_mode = "mcp";
  auto h_none = llm::check_ai_health(mcp, opts);
  CHECK(h_none.state == llm::AiHealth::State::McpNoClient);
  REQUIRE(llm::connect_mcp_client(proj, "cursor", opts, false));
  CHECK(llm::check_ai_health(mcp, opts).state == llm::AiHealth::State::Ready);
}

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
