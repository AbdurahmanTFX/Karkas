#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/config.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/http.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("discover: no service with a key is looked for, offered or connected while the agents of Karkas are switched off (ADR 0128)") {
  test::TempDir tmp{"api_off"};
  const std::string before = "[agents]\nmode = \"mcp\"\n";
  test::write(tmp.path() / "karkas.toml", before);
  test::FakeGetTransport http;
  models::DiscoverOptions env;
  env.home = tmp.path() / "home";
  env.project_root = tmp.path();
  env.http = &http;
  env.get_env = [](std::string_view k) { return k == "DEEPSEEK_API_KEY" ? std::optional<std::string>("sk-fake") : std::nullopt; };
  env.find_exe = [](const std::string& n) { return n == "ollama" || n == "agy" ? "/usr/bin/" + n : std::string(); };
  const auto found = models::discover(env);
  CHECK(found.apis.empty());
  CHECK(found.best_api() == nullptr);
  CHECK(http.requested_urls.empty());  // no server of this computer is asked
  REQUIRE(found.find_client("agy") != nullptr);
  CHECK(found.find_client("agy")->found);  // the user's AI is found as ever
  const auto connected = models::connect_mcp_client(tmp.path(), "agy", env);
  REQUIRE(connected);
  CHECK(connected->tier_name.empty());  // it serves no agents
  CHECK(test::read(tmp.path() / "karkas.toml") == before);

  const auto ds = models::api_from_preset("deepseek");
  REQUIRE(ds);
  const auto all = models::apply_api_preset(tmp.path(), *ds);
  REQUIRE_FALSE(all);
  CHECK(all.error().message == project::kOwnAgentsOff);
  const auto one = models::add_api_tier(tmp.path(), "deepseek", *ds);
  REQUIRE_FALSE(one);
  CHECK(one.error().message == project::kOwnAgentsOff);
  CHECK(test::read(tmp.path() / "karkas.toml") == before);

  // One that is there from before can be taken out.
  test::write(tmp.path() / "karkas.toml", before + "[models.deepseek]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\nbase_url = \"https://api.deepseek.com/v1\"\n");
  CHECK(models::disconnect_api(tmp.path(), *ds));
  CHECK_FALSE(base::contains(test::read(tmp.path() / "karkas.toml"), "deepseek"));
}

TEST_CASE("discover: apply_api_preset writes tiers, prices, resets stale fields, and passes load_config") {
  const test::OwnAgents on;
  test::TempDir tmp{"apply_preset"};
  test::write(tmp.path() / "karkas.toml", "[project]\nlang = \"cpp\"\n[agents]\nmode = \"mcp\"\n");

  auto ds = models::api_from_preset("deepseek");
  REQUIRE(ds);
  auto msg = models::apply_api_preset(tmp.path(), *ds);
  REQUIRE_MESSAGE(msg, (msg ? "" : msg.error().str()));

  auto cfg = project::load_config(tmp.path());
  REQUIRE_MESSAGE(cfg, (cfg ? "" : cfg.error().str()));
  CHECK(cfg->agents_mode == "api");
  REQUIRE(cfg->tier("strong") != nullptr);
  CHECK(cfg->tier("strong")->provider == "openai_compat");
  CHECK(cfg->tier("strong")->model == "deepseek-reasoner");
  CHECK(cfg->tier("strong")->base_url == "https://api.deepseek.com/v1");
  CHECK(cfg->tier("strong")->api_key_env == "DEEPSEEK_API_KEY");
  CHECK(cfg->prices.contains("deepseek-reasoner"));
  CHECK(cfg->prices.contains("deepseek-chat"));

  // Switching to Anthropic clears base_url and api_key_env cleanly.
  auto anth = models::api_from_preset("anthropic");
  REQUIRE(anth);
  REQUIRE(models::apply_api_preset(tmp.path(), *anth));
  auto cfg2 = project::load_config(tmp.path());
  REQUIRE(cfg2);
  REQUIRE(cfg2->tier("strong") != nullptr);
  CHECK(cfg2->tier("strong")->provider == "anthropic");
  CHECK(cfg2->tier("strong")->base_url.empty());
  CHECK(cfg2->tier("strong")->api_key_env.empty());
  CHECK(cfg2->prices.contains("claude-opus-5-5"));
}

TEST_CASE("discover: connect_mcp_client merges client configs safely and sets mode mcp") {
  const test::OwnAgents on;
  test::TempDir tmp{"connect_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj / ".cursor");
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // Existing unrelated server in .cursor/mcp.json must be preserved.
  test::write(proj / ".cursor" / "mcp.json", R"({"mcpServers":{"other":{"command":"foo"}}})");

  models::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };

  auto r = models::connect_mcp_client(proj, "cursor", env);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->config_file == proj / ".cursor" / "mcp.json");
  auto j = json::parse(test::read(r->config_file));
  CHECK(j["mcpServers"].contains("other"));
  CHECK(j["mcpServers"]["karkas"]["command"] == "/usr/local/bin/karkas");
  // A config read by one client names it: that server takes only the turns meant for Cursor or for any client (ADR 0056).
  CHECK(j["mcpServers"]["karkas"]["args"] == json::array({"--project", proj.string(), "mcp", "--client", "cursor"}));

  auto cfg = project::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->agents_mode == "mcp");

  // VS Code uses top-level "servers" key.
  auto rv = models::connect_mcp_client(proj, "vscode", env);
  REQUIRE(rv);
  auto jv = json::parse(test::read(proj / ".vscode" / "mcp.json"));
  CHECK(jv["servers"]["karkas"]["type"] == "stdio");

  // Codex uses TOML [mcp_servers.karkas].
  auto rc = models::connect_mcp_client(proj, "codex", env);
  REQUIRE(rc);
  auto ct = test::read(proj / ".codex" / "config.toml");
  CHECK(base::contains(ct, "[mcp_servers.karkas]"));
  CHECK(base::contains(ct, "/usr/local/bin/karkas"));
  CHECK(base::contains(ct, R"("--client", "codex")"));

  // Antigravity writes ~/.gemini/config/mcp_config.json.
  auto ra = models::connect_mcp_client(proj, "agy", env);
  REQUIRE(ra);
  CHECK(ra->config_file == home / ".gemini" / "config" / "mcp_config.json");
  auto ja = json::parse(test::read(ra->config_file));
  CHECK(ja["mcpServers"]["karkas"]["command"] == "/usr/local/bin/karkas");
}

// JSON and TOML hold UTF-8 only: a path with another byte would come back as the path of another folder (T-0035).
#ifndef _WIN32  // a name is made of letters there, not of bytes
TEST_CASE("discover: a project in a folder whose name is no UTF-8 is connected to nobody, and the files of the clients stay as they are") {
  test::TempDir tmp{"connect_bytes"};
  const auto proj = tmp.path() / "caf\xe9";
  std::error_code ec;
  if (!std::filesystem::create_directories(proj, ec)) return;  // this system takes no such name
  models::DiscoverOptions env;
  env.home = tmp.path() / "home";
  env.project_root = proj;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  const std::string other = "[mcp_servers.other]\ncommand = \"foo\"\n";
  test::write(proj / ".codex" / "config.toml", other);
  for (const std::string client : {"claude", "cursor", "vscode", "opencode", "codex", "agy"}) {
    CAPTURE(client);
    const auto r = models::connect_mcp_client(proj, client, env);
    REQUIRE_FALSE(r);
    CHECK_MESSAGE(base::contains(r.error().message, "UTF-8"), r.error().message);
  }
  CHECK(test::read(proj / ".codex" / "config.toml") == other);
  CHECK_FALSE(std::filesystem::exists(proj / ".mcp.json"));
  CHECK_FALSE(std::filesystem::exists(proj / ".cursor" / "mcp.json"));
  CHECK_FALSE(std::filesystem::exists(proj / ".claude" / "settings.json"));
  // What is only shown has the sign for an unknown one in its place.
  CHECK(base::contains(models::generic_mcp_snippet(proj, env.find_exe), "caf\xEF\xBF\xBD"));
  const auto cfg = project::load_config(proj);
  REQUIRE(cfg);
  const auto health = models::check_ai_health(*cfg, env);
  CHECK(json::parse(models::discovery_to_json(models::discover(env), proj, &*cfg, &health))["project"]["root"].get<std::string>().ends_with("caf\xEF\xBF\xBD"));
}
#endif

TEST_CASE("discover: connecting Claude Code puts the digest into each new chat, its settings stay the user's (ADR 0087)") {
  const test::OwnAgents on;
  test::TempDir tmp{"claude_hook"};
  auto proj = tmp.path() / "proj";
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  models::DiscoverOptions env;
  env.home = tmp.path() / "home";
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/opt/my tools/karkas" : ""; };
  const auto file = proj / ".claude" / "settings.json";
  const std::string command = "\"/opt/my tools/karkas\" now --hook";

  // No settings yet: the file holds the hook alone, and goes with it.
  auto r = models::connect_mcp_client(proj, "claude", env);
  REQUIRE(r);
  auto j = json::parse(test::read(file));
  REQUIRE(j["hooks"]["SessionStart"].size() == 1);
  // The size of the chat after each answer, and a whole big file before it is read (ADR 0088).
  CHECK(j["hooks"]["Stop"][0]["hooks"][0]["command"] == "\"/opt/my tools/karkas\" chat --stop-hook");
  CHECK(j["hooks"]["PreToolUse"][0]["matcher"] == "Read");
  CHECK(j["hooks"]["PreToolUse"][0]["hooks"][0]["command"] == "\"/opt/my tools/karkas\" chat --read-hook");
  auto entry = j["hooks"]["SessionStart"][0];
  CHECK(entry["matcher"] == "startup|clear|compact");  // not resume: that chat has it already
  CHECK(entry["hooks"][0]["type"] == "command");
  CHECK(entry["hooks"][0]["command"] == command);
  CHECK(base::contains(r->summary, ".claude/settings.json"));
  REQUIRE(models::disconnect_mcp_client(proj, "claude", env));
  CHECK_FALSE(std::filesystem::exists(file));

  // The user's own settings: kept, also their order and their hooks; connected twice, one hook of Karkas.
  const std::string mine =
      R"j({"permissions":{"allow":["Bash(ls)"]},"hooks":{"SessionStart":[{"hooks":[{"type":"command","command":"echo mine"}]}],"Stop":[{"hooks":[{"type":"command","command":"echo stop"}]}]},"env":{"A":"1"}})j";
  test::write(file, mine);
  REQUIRE(models::connect_mcp_client(proj, "claude", env));
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/bin/karkas" : ""; };
  REQUIRE(models::connect_mcp_client(proj, "claude", env));
  j = json::parse(test::read(file));
  CHECK(j["permissions"]["allow"][0] == "Bash(ls)");
  REQUIRE(j["hooks"]["SessionStart"].size() == 2);
  CHECK(j["hooks"]["SessionStart"][0]["hooks"][0]["command"] == "echo mine");
  CHECK(j["hooks"]["SessionStart"][1]["hooks"][0]["command"] == "\"/usr/bin/karkas\" now --hook");
  auto text = test::read(file);
  CHECK(text.find("permissions") < text.find("\"hooks\""));
  CHECK(text.find("\"hooks\"") < text.find("\"env\""));
  REQUIRE(models::disconnect_mcp_client(proj, "claude", env));
  CHECK(nlohmann::ordered_json::parse(test::read(file)) == nlohmann::ordered_json::parse(mine));

  // The model of the project's chats (ADR 0088): set, replaced, taken out; the rest stays.
  REQUIRE(models::set_claude_chat_model(proj, "sonnet"));
  CHECK(json::parse(test::read(file))["model"] == "sonnet");
  CHECK(json::parse(test::read(file))["env"]["A"] == "1");
  REQUIRE(models::set_claude_chat_model(proj, ""));
  CHECK_FALSE(json::parse(test::read(file)).contains("model"));

  // Settings Karkas cannot read are not touched: the connection stands, the hook is named.
  test::write(file, "{ // mine\n}");
  auto kept = models::connect_mcp_client(proj, "claude", env);
  REQUIRE(kept);
  CHECK(test::read(file) == "{ // mine\n}");
  CHECK(base::contains(kept->next_step, "now --hook"));
  // Another client gets no file of Claude Code.
  std::filesystem::remove_all(proj / ".claude");
  REQUIRE(models::connect_mcp_client(proj, "cursor", env));
  CHECK_FALSE(std::filesystem::exists(file));
}

TEST_CASE("discover: which clients start by themselves - the AIs connected to the project, or Claude Code (ADR 0075, 0076)") {
  const test::OwnAgents on;
  test::TempDir tmp{"launch"};
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  bool claude_installed = true;
  bool agy_installed = false;
  bool served = false;
  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [&](const std::string& n) {
    if (n == "karkas" || (claude_installed && n == "claude") || (agy_installed && n == "agy")) return "/usr/local/bin/" + n;
    return std::string();
  };
  opts.get_env = [&](std::string_view n) -> std::optional<std::string> {
    return served && n == models::kServedByClient ? std::optional<std::string>("1") : std::nullopt;
  };
  project::Config cfg;
  cfg.agents_mode = "mcp";
  cfg.mcp_launch = "auto";
  CHECK(models::resolve_launch(cfg, opts) == "auto");
  CHECK(models::launch_clients(cfg, opts) == std::vector<std::string>{"claude"});
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);
  CHECK(models::check_ai_health(cfg, opts).summary == "MCP (launch: Claude Code)");
  served = true;  // started by a client's kk_task: that client serves the turns
  CHECK(models::resolve_launch(cfg, opts).empty());
  served = false;
  claude_installed = false;
  CHECK(models::resolve_launch(cfg, opts).empty());
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::McpNoClient);

  // Antigravity connected to the project and installed: it starts by itself without Claude Code.
  agy_installed = true;
  REQUIRE(models::connect_mcp_client(proj, "agy", opts, true));
  auto reloaded = project::load_config(proj);
  REQUIRE(reloaded);
  cfg = *reloaded;
  CHECK(models::resolve_launch(cfg, opts) == "auto");
  CHECK(models::launch_clients(cfg, opts) == std::vector<std::string>{"agy"});
  CHECK(models::launch_client_for("agy", models::launch_clients(cfg, opts)) == "agy");
  CHECK(models::launch_client_for("", models::launch_clients(cfg, opts)) == "agy");
  CHECK(models::launch_client_for("cursor", models::launch_clients(cfg, opts)).empty());
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);
  CHECK(models::check_ai_health(cfg, opts).summary == "MCP (launch: Antigravity)");

  // Cursor only (an IDE without a headless CLI): the turns wait for Cursor even when Claude Code is installed.
  std::filesystem::remove_all(opts.home.value());
  test::write(proj / "karkas.toml", "[agents]\nmode = \"mcp\"\n");
  claude_installed = true;
  agy_installed = false;
  REQUIRE(models::connect_mcp_client(proj, "cursor", opts, false));
  cfg = *project::load_config(proj);
  CHECK(models::resolve_launch(cfg, opts).empty());
  cfg.mcp_client = "claude";
  CHECK(models::resolve_launch(cfg, opts) == "auto");
  CHECK(models::launch_clients(cfg, opts) == std::vector<std::string>{"claude"});
  // What the config names is taken as it is.
  cfg.mcp_launch = "codex";
  CHECK(models::resolve_launch(cfg, opts) == "codex");
  cfg.mcp_launch.clear();
  CHECK(models::resolve_launch(cfg, opts).empty());
}

TEST_CASE("discover: a registration by the client's own command counts as connected (claude mcp add, codex mcp add)") {
  test::TempDir tmp{"own_cmd"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.find_exe = [](const std::string&) { return std::string(); };
  auto connected = [&](const char* id) {
    for (const auto& c : models::discover_clients(opts)) {
      if (c.id == id) return c.connected;
    }
    return false;
  };
  CHECK_FALSE(connected("claude"));
  CHECK_FALSE(connected("codex"));
  json claude = {{"projects", {{base::normalize(proj).string(), {{"mcpServers", {{"karkas", {{"command", "karkas"}}}}}}}}}};
  test::write(home / ".claude.json", claude.dump());
  CHECK(connected("claude"));
  test::write(home / ".codex" / "config.toml",
              "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\"--project\", \"/elsewhere\", \"mcp\"]\n");
  CHECK_FALSE(connected("codex"));  // it serves another project
  test::write(home / ".codex" / "config.toml",
              "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\"--project\", \"" + base::normalize(proj).string() + "\", \"mcp\"]\n");
  CHECK(connected("codex"));
}

TEST_CASE("discover: Goose is not written into .mcp.json, and its YAML tells whether it is connected") {
  const test::OwnAgents on;
  test::TempDir tmp{"goose"};
  auto proj = tmp.path() / "proj";
  auto cfg_home = tmp.path() / "cfg";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = cfg_home;
  opts.find_exe = [](const std::string& n) { return n == "goose" ? "/usr/bin/goose" : ""; };

  auto r = models::connect_mcp_client(proj, "goose", opts, false);
  REQUIRE(r);
  CHECK_FALSE(std::filesystem::exists(proj / ".mcp.json"));
  CHECK(base::contains(r->next_step, "goose configure"));
  CHECK(r->tier_name == "mcp_goose");

  // Claude Code's .mcp.json does not make Goose look connected.
  REQUIRE(models::connect_mcp_client(proj, "claude", opts, false));
  auto clients = models::discover_clients(opts);
  auto goose = std::find_if(clients.begin(), clients.end(), [](const models::DiscoveredClient& c) { return c.id == "goose"; });
  REQUIRE(goose != clients.end());
  CHECK(goose->found);
  CHECK_FALSE(goose->connected);

  test::write(cfg_home / "goose" / "config.yaml",
              "extensions:\n  karkas:\n    cmd: karkas\n    args: [\"--project\", \"" + base::normalize(proj).string() + "\", \"mcp\"]\n");
  clients = models::discover_clients(opts);
  goose = std::find_if(clients.begin(), clients.end(), [](const models::DiscoveredClient& c) { return c.id == "goose"; });
  CHECK(goose->connected);
}

TEST_CASE("discover: add_api_tier and connect_mcp_client(switch_mode=false) allow mixing API and MCP per level") {
  const test::OwnAgents on;
  test::TempDir tmp{"mix_levels"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n[agents]\nmode = \"api\"\n");

  auto ds = models::api_from_preset("deepseek");
  REQUIRE(ds);
  REQUIRE(models::add_api_tier(proj, "deepseek", *ds));

  models::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  auto mc = models::connect_mcp_client(proj, "agy", env, false);
  REQUIRE_MESSAGE(mc, (mc ? "" : mc.error().str()));
  CHECK(mc->tier_name == "mcp_agy");

  auto cfg = project::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->agents_mode == "api");  // kept per-tier mode
  REQUIRE(cfg->tier("deepseek") != nullptr);
  CHECK(cfg->tier("deepseek")->provider == "openai_compat");
  REQUIRE(cfg->tier("mcp_agy") != nullptr);
  CHECK(cfg->tier("mcp_agy")->is_mcp());
  CHECK(cfg->tier("mcp_agy")->mcp_client == "agy");
  CHECK(cfg->tier("mcp_agy")->model.empty());  // the client runs its own model; no display name as a model (ADR 0056)
}

TEST_CASE("discover: disconnect_mcp_client undoes connect_mcp_client - the client's entry, its tier and the pins that named it") {
  const test::OwnAgents on;
  test::TempDir tmp{"disconnect_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // A server of the user's own in opencode.json stays.
  test::write(proj / "opencode.json", R"({"$schema":"https://opencode.ai/config.json","mcp":{"other":{"type":"local","command":["foo"]}}})");
  models::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" || n == "opencode" ? "/usr/local/bin/" + n : std::string(); };
  REQUIRE(models::connect_mcp_client(proj, "opencode", env));
  for (auto [sec, key] : {std::pair{"mcp.roles", "architect"}, {"mcp.levels", "2"}, {"mcp.blocks", "game.flow"}, {"roles", "tester"}}) {
    REQUIRE(project::write_config_value(proj, sec, key, std::string("mcp_opencode")));
  }
  REQUIRE(project::write_config_value(proj, "mcp.roles", "worker", std::string("cheap")));
  REQUIRE(project::write_config_value(proj, "agents", "launch", std::string("opencode")));
  // Cursor's file held karkas only: it goes, and so does the folder connect made for it.
  REQUIRE(models::connect_mcp_client(proj, "cursor", env, false));

  auto r = models::disconnect_mcp_client(proj, "opencode", env);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->tier_name == "mcp_opencode");
  auto j = json::parse(test::read(proj / "opencode.json"));
  CHECK(j["mcp"].contains("other"));
  CHECK_FALSE(j["mcp"].contains("karkas"));
  auto cfg = project::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->tier("mcp_opencode") == nullptr);
  CHECK(cfg->mcp_maps.roles.at("architect") != "mcp_opencode");
  CHECK(cfg->api_maps.roles.at("tester") != "mcp_opencode");
  CHECK_FALSE(cfg->mcp_maps.levels.contains(2));
  CHECK_FALSE(cfg->mcp_maps.block_tiers.contains("game.flow"));
  CHECK(cfg->mcp_maps.roles.at("worker") == "cheap");
  CHECK(cfg->mcp_launch == "auto");
  CHECK(r->unpinned.size() == 4);
  CHECK(cfg->tier("mcp_cursor") != nullptr);  // only the client named goes
  models::DiscoverOptions o = env;
  o.project_root = proj;
  for (const auto& c : models::discover_clients(o)) {
    if (c.id == "opencode") CHECK_FALSE(c.connected);
  }
  CHECK(r->next_step.empty());

  REQUIRE(models::disconnect_mcp_client(proj, "cursor", env));
  CHECK_FALSE(std::filesystem::exists(proj / ".cursor"));
  CHECK_FALSE(project::load_config(proj)->tier("mcp_cursor"));

  // Codex keeps it in TOML.
  test::write(proj / ".codex" / "config.toml", "model = \"o3\"\n");
  REQUIRE(models::connect_mcp_client(proj, "codex", env, false));
  REQUIRE(models::disconnect_mcp_client(proj, "codex", env));
  auto ct = test::read(proj / ".codex" / "config.toml");
  CHECK_FALSE(base::contains(ct, "karkas"));
  CHECK(base::contains(ct, "model = \"o3\""));
}

TEST_CASE("discover: disconnect_api takes out every tier of the AI and the pins that named them, and nothing else") {
  const test::OwnAgents on;
  test::TempDir tmp{"disconnect_api"};
  auto proj = tmp.path();
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  auto ds = models::api_from_preset("deepseek");
  REQUIRE(ds);
  REQUIRE(models::apply_api_preset(proj, *ds));         // strong, medium, cheap
  REQUIRE(models::add_api_tier(proj, "deepseek", *ds));  // and one more, by name
  auto oll = models::api_from_preset("ollama");
  REQUIRE(oll);
  REQUIRE(models::add_api_tier(proj, "local", *oll));    // another AI stays
  REQUIRE(project::write_config_value(proj, "roles", "architect", std::string("deepseek:deepseek-reasoner")));  // with another of its models
  REQUIRE(project::write_config_value(proj, "routing", "task", std::string("deepseek")));
  REQUIRE(project::write_config_value(proj, "levels", "2", std::string("strong")));
  REQUIRE(project::write_config_value(proj, "mcp.blocks", "game.flow", std::string("cheap")));
  REQUIRE(project::write_config_value(proj, "roles", "tester", std::string("local")));

  auto r = models::disconnect_api(proj, *ds);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->tiers == std::vector<std::string>{"cheap", "deepseek", "medium", "strong"});
  CHECK(r->unpinned.size() == 4);
  CHECK(base::contains(r->summary, "DeepSeek"));
  auto cfg = project::load_config(proj);
  REQUIRE(cfg);
  for (const char* t : {"strong", "medium", "cheap", "deepseek"}) CHECK_MESSAGE(cfg->tier(t) == nullptr, t);
  CHECK(cfg->tier("local") != nullptr);
  CHECK(cfg->api_maps.roles.at("tester") == "local");
  CHECK_FALSE(cfg->api_maps.roles.at("architect").starts_with("deepseek"));
  CHECK(cfg->task_tier.empty());
  CHECK_FALSE(cfg->api_maps.levels.contains(2));
  CHECK_FALSE(cfg->mcp_maps.block_tiers.contains("game.flow"));
  // Nothing of it is left: it says so.
  CHECK_FALSE(models::disconnect_api(proj, *ds));
}

TEST_CASE("discover: disconnect_mcp_client leaves what serves another project, and names what the client registered itself") {
  const test::OwnAgents on;
  test::TempDir tmp{"disconnect_other"};
  auto home = tmp.path() / "home";
  auto a = tmp.path() / "a";
  auto b = tmp.path() / "b";
  std::filesystem::create_directories(a);
  std::filesystem::create_directories(b);
  models::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? std::string("/usr/local/bin/karkas") : std::string(); };
  // Antigravity's config is global and serves b now: a's disconnect takes a's tier only.
  REQUIRE(models::connect_mcp_client(a, "agy", env, false));
  REQUIRE(models::connect_mcp_client(b, "agy", env, false));
  auto r = models::disconnect_mcp_client(a, "agy", env);
  REQUIRE(r);
  auto ja = json::parse(test::read(home / ".gemini" / "config" / "mcp_config.json"));
  CHECK(ja["mcpServers"]["karkas"]["args"][1] == base::normalize(b).string());
  CHECK(project::load_config(a)->tier("mcp_agy") == nullptr);
  CHECK(project::load_config(b)->tier("mcp_agy") != nullptr);

  // `claude mcp add` wrote ~/.claude.json: Karkas does not edit that file, it says how to remove it.
  test::write(home / ".claude.json", R"({"mcpServers":{"karkas":{"command":"karkas","args":["mcp"]}}})");
  REQUIRE(models::connect_mcp_client(a, "claude", env, false));
  REQUIRE(project::write_config_value(a, "agents", "client", std::string("claude")));
  auto rc = models::disconnect_mcp_client(a, "claude", env);
  REQUIRE(rc);
  CHECK_FALSE(std::filesystem::exists(a / ".mcp.json"));
  CHECK(project::load_config(a)->mcp_client == "any");
  CHECK_MESSAGE(base::contains(rc->next_step, "claude mcp remove karkas"), rc->next_step);
  CHECK_FALSE(models::disconnect_mcp_client(a, "nope", env));
}

TEST_CASE("discover: an entry that cannot start Karkas is told apart from a connection, and Karkas repairs its own (ADR 0084)") {
  test::TempDir tmp{"dead_entry"};
  const auto home = tmp.path() / "home";
  const auto proj = base::normalize(tmp.path() / "proj");
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  std::string karkas = "/usr/local/bin/karkas";
  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  opts.find_exe = [&](const std::string& n) { return n == "karkas" ? karkas : n == "agy" || n == "opencode" ? "/usr/local/bin/" + n : std::string(); };
  REQUIRE(models::connect_mcp_client(proj, "agy", opts, true));
  REQUIRE(models::connect_mcp_client(proj, "opencode", opts, true));
  const auto agy_file = home / ".gemini" / "config" / "mcp_config.json";
  const auto oc_file = proj / "opencode.json";
  auto client = [&](const std::string& id) {
    for (const auto& c : models::discover_clients(opts)) {
      if (c.id == id) return c;
    }
    return models::DiscoveredClient{};
  };
  const auto cfg = *project::load_config(proj);
  CHECK(client("agy").dead_command.empty());
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);
  CHECK(models::repair_mcp_entries(proj, opts).empty());  // nothing to do

  // What karkas-gui wrote on Windows: the bare name, where PATH has no karkas. Antigravity then ran without the tools.
  auto set_command = [](const std::filesystem::path& f, const char* key, const std::string& command) {
    auto text = json::parse(test::read(f));
    auto& c = text[key]["karkas"]["command"];
    (c.is_array() ? c[0] : c) = command;
    test::write(f, text.dump(2));
  };
  karkas.clear();
  set_command(agy_file, "mcpServers", "karkas");
  CHECK(client("agy").connected);
  CHECK(client("agy").dead_command == "karkas");
  CHECK(client("agy").entry_path == agy_file);
  auto h = models::check_ai_health(cfg, opts);
  CHECK(h.state == models::AiHealth::State::McpNoClient);
  const auto issues = base::join(h.issues, "\n");
  CHECK_MESSAGE(base::contains(issues, "Antigravity cannot start Karkas"), issues);
  CHECK(base::contains(issues, "karkas ai connect agy"));

  // A Karkas that was moved or deleted: the entries of this project get the path of the one that runs.
  karkas = "/opt/new/karkas";
  const std::string gone = (tmp.path() / "karkas-0.2" / "karkas").string();
  set_command(agy_file, "mcpServers", gone);
  set_command(oc_file, "mcp", gone);
  auto j = json::parse(test::read(agy_file));
  j["mcpServers"]["other"] = {{"command", "foo"}};
  j["theme"] = "dark";
  test::write(agy_file, j.dump(2));
  auto fixed = models::repair_mcp_entries(proj, opts);
  REQUIRE(fixed.size() == 2);
  for (const auto& r : fixed) {
    CHECK_MESSAGE(r.error.empty(), r.error);
    CHECK(r.was == gone);
    CHECK(r.now == karkas);
  }
  j = json::parse(test::read(agy_file));
  CHECK(j["mcpServers"]["karkas"]["command"] == karkas);
  CHECK(j["mcpServers"]["karkas"]["args"] == json::array({"--project", proj.string(), "mcp", "--client", "agy"}));
  CHECK(j["mcpServers"]["other"]["command"] == "foo");
  CHECK(j["theme"] == "dark");
  auto oc = json::parse(test::read(oc_file));
  CHECK(oc["mcp"]["karkas"]["command"][0] == karkas);
  CHECK(oc["mcp"]["karkas"]["command"][1] == "--project");
  CHECK(models::check_ai_health(cfg, opts).state == models::AiHealth::State::Ready);

  // Codex keeps it in TOML.
  REQUIRE(models::connect_mcp_client(proj, "codex", opts, false));
  const auto codex_file = proj / ".codex" / "config.toml";
  test::write(codex_file, "[mcp_servers.karkas]\ncommand = " + json(gone).dump() + "\nargs = []\n");
  CHECK(client("codex").dead_command == gone);
  REQUIRE(models::repair_mcp_entries(proj, opts).size() == 1);
  CHECK(client("codex").dead_command.empty());

  // Claude Code's hook starts the same program (ADR 0087); one the user took out stays out.
  REQUIRE(models::connect_mcp_client(proj, "claude", opts, false));
  const auto hook_file = proj / ".claude" / "settings.json";
  const auto gone_hook = std::filesystem::path(gone).generic_string();  // as the hook names a program, on Windows too
  test::write(hook_file, base::replace_all(test::read(hook_file), karkas, gone_hook));
  set_command(proj / ".mcp.json", "mcpServers", gone);
  CHECK_FALSE(models::repair_mcp_entries(proj, opts).empty());
  CHECK(base::contains(test::read(hook_file), karkas));
  CHECK_FALSE(base::contains(test::read(hook_file), gone_hook));
  std::filesystem::remove(hook_file);
  set_command(proj / ".mcp.json", "mcpServers", gone);
  CHECK_FALSE(models::repair_mcp_entries(proj, opts).empty());
  CHECK_FALSE(std::filesystem::exists(hook_file));

  // Another project's entry and one the user wrote without a project are not Karkas's to change.
  test::write(agy_file, json{{"mcpServers", {{"karkas", {{"command", gone}, {"args", {"--project", "/elsewhere", "mcp"}}}}}}}.dump());
  CHECK(models::repair_mcp_entries(proj, opts).empty());
  test::write(agy_file, json{{"mcpServers", {{"karkas", {{"command", gone}, {"args", {"mcp"}}}}}}}.dump());
  CHECK(client("agy").dead_command == gone);
  CHECK(models::repair_mcp_entries(proj, opts).empty());
  CHECK(base::contains(test::read(agy_file), json(gone).dump()));
}

TEST_CASE("discover: OpenCode's own config in ~/.config, with comments and its servers one level down (ADR 0084)") {
  test::TempDir tmp{"opencode_cfg"};
  const auto home = tmp.path() / "home";
  const auto proj = base::normalize(tmp.path() / "proj");
  std::filesystem::create_directories(proj);
  models::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "AppData";  // Windows: %APPDATA%, where OpenCode does not look
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? std::string("/usr/local/bin/karkas") : std::string(); };
  auto opencode = [&] {
    for (const auto& c : models::discover_clients(opts)) {
      if (c.id == "opencode") return c;
    }
    return models::DiscoveredClient{};
  };
  CHECK_FALSE(opencode().found);
  const auto file = home / ".config" / "opencode" / "opencode.jsonc";
  auto entry = [&](const std::string& project) {
    return "{\n  // mine\n  \"mcp\": {\"servers\": {\"karkas\": {\"type\": \"local\", \"command\": [\"/usr/local/bin/karkas\", \"-C\", " +
           json(project).dump() + ", \"mcp\"]}}}\n}\n";
  };
  test::write(file, entry(proj.string()));
  CHECK(opencode().found);
  CHECK(opencode().connected);
  CHECK(opencode().entry_path == file);
  test::write(file, entry("/elsewhere"));
  CHECK_FALSE(opencode().connected);
  // In a project: an entry one level down is replaced where it stands and taken out again.
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  test::write(proj / "opencode.json", R"({"mcp":{"servers":{"karkas":{"type":"local","command":["old"]}}}})");
  REQUIRE(models::connect_mcp_client(proj, "opencode", opts, false));
  auto j = json::parse(test::read(proj / "opencode.json"));
  CHECK(j["mcp"]["servers"]["karkas"]["command"][0] == "/usr/local/bin/karkas");
  CHECK_FALSE(j["mcp"].contains("karkas"));
  REQUIRE(models::disconnect_mcp_client(proj, "opencode", opts));
  CHECK_FALSE(opencode().connected);
}

TEST_CASE("discover: a client connected to a project whose AI does the work leaves the mode, and gets the snapshot and the gate (ADR 0123)") {
  test::TempDir tmp{"connect_tool"};
  const auto proj = tmp.path() / "proj";
  test::write(proj / "karkas.toml", "[agents]\nmode = \"tool\"\n");
  models::DiscoverOptions env;
  env.home = tmp.path() / "home";
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/bin/karkas" : ""; };
  REQUIRE(models::connect_mcp_client(proj, "claude", env));
  CHECK(test::read(proj / "karkas.toml") == "[agents]\nmode = \"tool\"\n");  // no agents of Karkas, so no tier for them
  const auto hooks = json::parse(test::read(proj / ".claude" / "settings.json"))["hooks"];
  CHECK(hooks["UserPromptSubmit"][0]["hooks"][0]["command"] == "\"/usr/bin/karkas\" snapshot --hook");
  REQUIRE(hooks["Stop"].size() == 2);
  CHECK(hooks["Stop"][0]["hooks"][0]["command"] == "\"/usr/bin/karkas\" chat --stop-hook");
  CHECK(hooks["Stop"][1]["hooks"][0]["command"] == "\"/usr/bin/karkas\" done --hook");
  CHECK(hooks["SessionStart"].size() == 1);
  CHECK(hooks["PreToolUse"].size() == 1);
  // Connected again: each hook once.
  REQUIRE(models::connect_mcp_client(proj, "claude", env));
  CHECK(json::parse(test::read(proj / ".claude" / "settings.json"))["hooks"] == hooks);
  REQUIRE(models::disconnect_mcp_client(proj, "claude", env));
  CHECK_FALSE(std::filesystem::exists(proj / ".claude" / "settings.json"));
  for (const auto& k : models::mcp_client_kinds()) {  // there are no turns to serve
    const auto r = models::connect_mcp_client(proj, k.id, env);
    REQUIRE_MESSAGE(r, k.id);
    CHECK_FALSE_MESSAGE((base::contains(r->next_step, "turns") || base::contains(r->next_step, "kk_agent")), r->next_step);
    CHECK_MESSAGE(r->next_step.ends_with(", then tell it in its own chat what you want done."), r->next_step);
  }
}
