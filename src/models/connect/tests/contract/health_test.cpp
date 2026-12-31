#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/health.hpp"
#include "kk/project/config.hpp"
#include "kk/test/http.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("discover: check_ai_health reports NoModels, MissingKey, LocalUnreachable and Ready") {
  FakeGetTransport http;
  models::DiscoverOptions opts;
  opts.http = &http;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };

  project::Config empty;
  CHECK(models::check_ai_health(empty, opts).state == models::AiHealth::State::NoModels);

  project::Config cloud;
  for (const char* t : {"strong", "medium", "cheap"}) {
    cloud.models[t] = {"openai_compat", "deepseek-chat", "https://api.deepseek.com/v1", "", "auto", "DEEPSEEK_API_KEY"};
  }
  auto h_miss = models::check_ai_health(cloud, opts);
  CHECK(h_miss.state == models::AiHealth::State::MissingKey);
  CHECK(h_miss.missing_env == "DEEPSEEK_API_KEY");
  CHECK(h_miss.issues.size() == 1);  // one line per variable, not per tier

  opts.get_env = [](std::string_view k) -> std::optional<std::string> {
    return k == "DEEPSEEK_API_KEY" ? std::optional<std::string>("sk-ok") : std::nullopt;
  };
  auto ready = models::check_ai_health(cloud, opts);
  CHECK(ready.state == models::AiHealth::State::Ready);
  CHECK(ready.summary == "API");

  project::Config local;
  for (const char* t : {"strong", "medium", "cheap"}) {
    local.models[t] = {"openai_compat", "qwen3-coder", "http://127.0.0.1:11434/v1", "", "auto", ""};
  }
  CHECK(models::check_ai_health(local, opts).state == models::AiHealth::State::LocalUnreachable);

  http.responses["http://127.0.0.1:11434/api/tags"] = {200, {}, R"({"models":[{"name":"qwen3-coder"}]})"};
  CHECK(models::check_ai_health(local, opts).state == models::AiHealth::State::Ready);

  // Per-tier MCP entry (provider = "mcp") is selectable alongside API tiers and requires no API key.
  project::Config mixed = cloud;
  mixed.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  mixed.levels[0] = "mcp_agy";
  CHECK(mixed.has_mcp_tier());
  CHECK(mixed.tier("mcp_agy")->key_env().empty());
  auto h_mixed = models::check_ai_health(mixed, opts);
  CHECK(h_mixed.state == models::AiHealth::State::Ready);
  CHECK(h_mixed.summary == "API + MCP");
}

TEST_CASE("discover: check_ai_health looks at the AI of the chat too (ADR 0098)") {
  models::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view name) { return name == "MEDIUM_KEY" ? std::nullopt : std::optional<std::string>("set"); };
  project::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"openai_compat", t, "https://api.deepseek.com/v1", "", "auto", "OTHER_KEY"};
  cfg.models["medium"].api_key_env = "MEDIUM_KEY";
  // No agent goes to medium: only the assistant is left with it.
  for (const char* role : {"worker", "navigator", "tester", "integration_tester", "composer", "designer"}) cfg.roles[role] = "cheap";
  cfg.escalate.clear();
  REQUIRE(cfg.assistant_tier() == "medium");
  const auto h = models::check_ai_health(cfg, opts);
  CHECK(h.state == models::AiHealth::State::MissingKey);
  CHECK(h.missing_env == "MEDIUM_KEY");
  cfg.roles["assistant"] = "strong";
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);
  // The model chosen for the whole project answers in the chat too: what lacks says so.
  cfg.roles.erase("assistant");
  cfg.levels[0] = "gone";
  const auto pinned = models::check_ai_health(cfg, opts);
  CHECK(pinned.state == models::AiHealth::State::UndefinedTier);
  CHECK_MESSAGE(base::contains(pinned.detail, "the chat, level 0"), pinned.detail);
}

TEST_CASE("discover: check_ai_health names the tiers the agents use but karkas.toml lacks (ADR 0056)") {
  models::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };

  // Only a named tier was added ("+ Add"): the roles and the workers' routing still use strong / medium / cheap.
  project::Config cfg;
  cfg.models["deepseek"] = {"openai_compat", "deepseek-chat", "https://api.deepseek.com/v1", "", "auto", "DEEPSEEK_API_KEY"};
  auto h = models::check_ai_health(cfg, opts);
  CHECK(h.state == models::AiHealth::State::UndefinedTier);
  CHECK(h.summary == "no [models.cheap]");
  CHECK(base::contains(h.detail, "worker routing"));
  CHECK(h.issues.size() == 3);

  // Every role and the workers pinned to it: nothing else is needed.
  for (auto& [role, tier] : cfg.roles) tier = "deepseek";
  for (const char* role : {"integration_tester", "composer", "ask"}) cfg.roles[role] = "deepseek";
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);
  cfg.levels[1] = "missing";
  auto h2 = models::check_ai_health(cfg, opts);
  CHECK(h2.state == models::AiHealth::State::UndefinedTier);
  CHECK(base::contains(h2.detail, "level 1"));

  // Mode mcp with any client: tiers are hints, an undefined one is no problem.
  project::Config mcp;
  mcp.agents_mode = "mcp";
  CHECK(models::check_ai_health(mcp, opts).state == models::AiHealth::State::Ready);
}

TEST_CASE("discover: an MCP tier whose client has no karkas entry for the project is reported (ADR 0056)") {
  test::TempDir tmp{"health_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");

  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };

  project::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"anthropic", "claude-sonnet-5-5"};
  cfg.models["mcp_agy"] = {"mcp", "", "", "", "auto", "", "agy"};
  cfg.levels[1] = "mcp_agy";
  auto h = models::check_ai_health(cfg, opts);
  CHECK(h.state == models::AiHealth::State::McpNoClient);
  CHECK(h.unconnected_client == "agy");
  CHECK(h.summary == "Antigravity not connected");

  REQUIRE(models::connect_mcp_client(proj, "agy", opts, false));
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);

  // Antigravity's config is global: once it serves another project, this one is not connected any more.
  auto other = tmp.path() / "other";
  std::filesystem::create_directories(other);
  auto r = models::connect_mcp_client(other, "agy", opts, false);
  REQUIRE(r);
  CHECK(base::contains(r->summary, "replaced the entry of " + base::normalize(proj).string()));
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::McpNoClient);

  // Mode mcp without a launcher: some client must have karkas registered for the project.
  project::Config mcp;
  mcp.agents_mode = "mcp";
  auto h_none = models::check_ai_health(mcp, opts);
  CHECK(h_none.state == models::AiHealth::State::McpNoClient);
  REQUIRE(models::connect_mcp_client(proj, "cursor", opts, false));
  CHECK(models::check_ai_health(mcp, opts).state == models::AiHealth::State::Ready);
}

TEST_CASE("discover: where the AI of the user does the work a connected client is all it needs, no key and no tier (ADR 0123)") {
  test::TempDir tmp{"health_tool"};
  const auto proj = tmp.path() / "proj";
  test::write(proj / "karkas.toml", "[agents]\nmode = \"tool\"\n");
  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  project::Config cfg;
  cfg.agents_mode = "tool";
  const auto none = models::check_ai_health(cfg, opts);
  CHECK(none.state == models::AiHealth::State::McpNoClient);
  CHECK_MESSAGE(base::contains(none.detail, "karkas ai connect"), none.detail);
  REQUIRE(models::connect_mcp_client(proj, "cursor", opts));
  const auto one = models::check_ai_health(cfg, opts);
  CHECK(one.state == models::AiHealth::State::Ready);
  CHECK(one.summary == "Cursor");
  CHECK(one.issues.empty());
  REQUIRE(models::connect_mcp_client(proj, "claude", opts));  // it reads .mcp.json, which stands for any other client too
  CHECK(models::check_ai_health(cfg, opts).summary == "Claude Code, Cursor");
}
