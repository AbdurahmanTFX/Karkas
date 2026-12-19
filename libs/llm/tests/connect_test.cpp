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

TEST_CASE("discover: apply_api_preset writes tiers, prices, resets stale fields, and passes load_config") {
  test::TempDir tmp{"apply_preset"};
  test::write(tmp.path() / "karkas.toml", "[project]\nlang = \"cpp\"\n[agents]\nmode = \"mcp\"\n");

  auto ds = llm::api_from_preset("deepseek");
  REQUIRE(ds);
  auto msg = llm::apply_api_preset(tmp.path(), *ds);
  REQUIRE_MESSAGE(msg, (msg ? "" : msg.error().str()));

  auto cfg = core::load_config(tmp.path());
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
  auto anth = llm::api_from_preset("anthropic");
  REQUIRE(anth);
  REQUIRE(llm::apply_api_preset(tmp.path(), *anth));
  auto cfg2 = core::load_config(tmp.path());
  REQUIRE(cfg2);
  REQUIRE(cfg2->tier("strong") != nullptr);
  CHECK(cfg2->tier("strong")->provider == "anthropic");
  CHECK(cfg2->tier("strong")->base_url.empty());
  CHECK(cfg2->tier("strong")->api_key_env.empty());
  CHECK(cfg2->prices.contains("claude-opus-5-5"));
}

TEST_CASE("discover: connect_mcp_client merges client configs safely and sets mode mcp") {
  test::TempDir tmp{"connect_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj / ".cursor");
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // Existing unrelated server in .cursor/mcp.json must be preserved.
  test::write(proj / ".cursor" / "mcp.json", R"({"mcpServers":{"other":{"command":"foo"}}})");

  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };

  auto r = llm::connect_mcp_client(proj, "cursor", env);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->config_file == proj / ".cursor" / "mcp.json");
  auto j = json::parse(test::read(r->config_file));
  CHECK(j["mcpServers"].contains("other"));
  CHECK(j["mcpServers"]["karkas"]["command"] == "/usr/local/bin/karkas");
  // A config read by one client names it: that server takes only the turns meant for Cursor or for any client (ADR 0056).
  CHECK(j["mcpServers"]["karkas"]["args"] == json::array({"--project", proj.string(), "mcp", "--client", "cursor"}));

  auto cfg = core::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->agents_mode == "mcp");

  // VS Code uses top-level "servers" key.
  auto rv = llm::connect_mcp_client(proj, "vscode", env);
  REQUIRE(rv);
  auto jv = json::parse(test::read(proj / ".vscode" / "mcp.json"));
  CHECK(jv["servers"]["karkas"]["type"] == "stdio");

  // Codex uses TOML [mcp_servers.karkas].
  auto rc = llm::connect_mcp_client(proj, "codex", env);
  REQUIRE(rc);
  auto ct = test::read(proj / ".codex" / "config.toml");
  CHECK(core::contains(ct, "[mcp_servers.karkas]"));
  CHECK(core::contains(ct, "/usr/local/bin/karkas"));
  CHECK(core::contains(ct, R"("--client", "codex")"));

  // Antigravity writes ~/.gemini/config/mcp_config.json.
  auto ra = llm::connect_mcp_client(proj, "agy", env);
  REQUIRE(ra);
  CHECK(ra->config_file == home / ".gemini" / "config" / "mcp_config.json");
  auto ja = json::parse(test::read(ra->config_file));
  CHECK(ja["mcpServers"]["karkas"]["command"] == "/usr/local/bin/karkas");
}

TEST_CASE("discover: connecting Claude Code puts the digest into each new chat, its settings stay the user's (ADR 0087)") {
  test::TempDir tmp{"claude_hook"};
  auto proj = tmp.path() / "proj";
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  llm::DiscoverOptions env;
  env.home = tmp.path() / "home";
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/opt/my tools/karkas" : ""; };
  const auto file = proj / ".claude" / "settings.json";
  const std::string command = "\"/opt/my tools/karkas\" now --hook";

  // No settings yet: the file holds the hook alone, and goes with it.
  auto r = llm::connect_mcp_client(proj, "claude", env);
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
  CHECK(core::contains(r->summary, ".claude/settings.json"));
  REQUIRE(llm::disconnect_mcp_client(proj, "claude", env));
  CHECK_FALSE(std::filesystem::exists(file));

  // The user's own settings: kept, also their order and their hooks; connected twice, one hook of Karkas.
  const std::string mine =
      R"j({"permissions":{"allow":["Bash(ls)"]},"hooks":{"SessionStart":[{"hooks":[{"type":"command","command":"echo mine"}]}],"Stop":[{"hooks":[{"type":"command","command":"echo stop"}]}]},"env":{"A":"1"}})j";
  test::write(file, mine);
  REQUIRE(llm::connect_mcp_client(proj, "claude", env));
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/bin/karkas" : ""; };
  REQUIRE(llm::connect_mcp_client(proj, "claude", env));
  j = json::parse(test::read(file));
  CHECK(j["permissions"]["allow"][0] == "Bash(ls)");
  REQUIRE(j["hooks"]["SessionStart"].size() == 2);
  CHECK(j["hooks"]["SessionStart"][0]["hooks"][0]["command"] == "echo mine");
  CHECK(j["hooks"]["SessionStart"][1]["hooks"][0]["command"] == "\"/usr/bin/karkas\" now --hook");
  auto text = test::read(file);
  CHECK(text.find("permissions") < text.find("\"hooks\""));
  CHECK(text.find("\"hooks\"") < text.find("\"env\""));
  REQUIRE(llm::disconnect_mcp_client(proj, "claude", env));
  CHECK(nlohmann::ordered_json::parse(test::read(file)) == nlohmann::ordered_json::parse(mine));

  // The model of the project's chats (ADR 0088): set, replaced, taken out; the rest stays.
  REQUIRE(llm::set_claude_chat_model(proj, "sonnet"));
  CHECK(json::parse(test::read(file))["model"] == "sonnet");
  CHECK(json::parse(test::read(file))["env"]["A"] == "1");
  REQUIRE(llm::set_claude_chat_model(proj, ""));
  CHECK_FALSE(json::parse(test::read(file)).contains("model"));

  // Settings Karkas cannot read are not touched: the connection stands, the hook is named.
  test::write(file, "{ // mine\n}");
  auto kept = llm::connect_mcp_client(proj, "claude", env);
  REQUIRE(kept);
  CHECK(test::read(file) == "{ // mine\n}");
  CHECK(core::contains(kept->next_step, "now --hook"));
  // Another client gets no file of Claude Code.
  std::filesystem::remove_all(proj / ".claude");
  REQUIRE(llm::connect_mcp_client(proj, "cursor", env));
  CHECK_FALSE(std::filesystem::exists(file));
}

TEST_CASE("discover: which clients start by themselves - the AIs connected to the project, or Claude Code (ADR 0075, 0076)") {
  test::TempDir tmp{"launch"};
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  bool claude_installed = true;
  bool agy_installed = false;
  bool served = false;
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [&](const std::string& n) {
    if (n == "karkas" || (claude_installed && n == "claude") || (agy_installed && n == "agy")) return "/usr/local/bin/" + n;
    return std::string();
  };
  opts.get_env = [&](std::string_view n) -> std::optional<std::string> {
    return served && n == llm::kServedByClient ? std::optional<std::string>("1") : std::nullopt;
  };
  core::Config cfg;
  cfg.agents_mode = "mcp";
  cfg.mcp_launch = "auto";
  CHECK(llm::resolve_launch(cfg, opts) == "auto");
  CHECK(llm::launch_clients(cfg, opts) == std::vector<std::string>{"claude"});
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(llm::check_ai_health(cfg, opts).summary == "MCP (launch: Claude Code)");
  served = true;  // started by a client's kk_task: that client serves the turns
  CHECK(llm::resolve_launch(cfg, opts).empty());
  served = false;
  claude_installed = false;
  CHECK(llm::resolve_launch(cfg, opts).empty());
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::McpNoClient);

  // Antigravity connected to the project and installed: it starts by itself without Claude Code.
  agy_installed = true;
  REQUIRE(llm::connect_mcp_client(proj, "agy", opts, true));
  auto reloaded = core::load_config(proj);
  REQUIRE(reloaded);
  cfg = *reloaded;
  CHECK(llm::resolve_launch(cfg, opts) == "auto");
  CHECK(llm::launch_clients(cfg, opts) == std::vector<std::string>{"agy"});
  CHECK(llm::launch_client_for("agy", llm::launch_clients(cfg, opts)) == "agy");
  CHECK(llm::launch_client_for("", llm::launch_clients(cfg, opts)) == "agy");
  CHECK(llm::launch_client_for("cursor", llm::launch_clients(cfg, opts)).empty());
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(llm::check_ai_health(cfg, opts).summary == "MCP (launch: Antigravity)");

  // Cursor only (an IDE without a headless CLI): the turns wait for Cursor even when Claude Code is installed.
  std::filesystem::remove_all(opts.home.value());
  test::write(proj / "karkas.toml", "[agents]\nmode = \"mcp\"\n");
  claude_installed = true;
  agy_installed = false;
  REQUIRE(llm::connect_mcp_client(proj, "cursor", opts, false));
  cfg = *core::load_config(proj);
  CHECK(llm::resolve_launch(cfg, opts).empty());
  cfg.mcp_client = "claude";
  CHECK(llm::resolve_launch(cfg, opts) == "auto");
  CHECK(llm::launch_clients(cfg, opts) == std::vector<std::string>{"claude"});
  // What the config names is taken as it is.
  cfg.mcp_launch = "codex";
  CHECK(llm::resolve_launch(cfg, opts) == "codex");
  cfg.mcp_launch.clear();
  CHECK(llm::resolve_launch(cfg, opts).empty());
}

TEST_CASE("discover: a registration by the client's own command counts as connected (claude mcp add, codex mcp add)") {
  test::TempDir tmp{"own_cmd"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.find_exe = [](const std::string&) { return std::string(); };
  auto connected = [&](const char* id) {
    for (const auto& c : llm::discover_clients(opts)) {
      if (c.id == id) return c.connected;
    }
    return false;
  };
  CHECK_FALSE(connected("claude"));
  CHECK_FALSE(connected("codex"));
  json claude = {{"projects", {{core::normalize(proj).string(), {{"mcpServers", {{"karkas", {{"command", "karkas"}}}}}}}}}};
  test::write(home / ".claude.json", claude.dump());
  CHECK(connected("claude"));
  test::write(home / ".codex" / "config.toml",
              "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\"--project\", \"/elsewhere\", \"mcp\"]\n");
  CHECK_FALSE(connected("codex"));  // it serves another project
  test::write(home / ".codex" / "config.toml",
              "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\"--project\", \"" + core::normalize(proj).string() + "\", \"mcp\"]\n");
  CHECK(connected("codex"));
}

TEST_CASE("discover: Goose is not written into .mcp.json, and its YAML tells whether it is connected") {
  test::TempDir tmp{"goose"};
  auto proj = tmp.path() / "proj";
  auto cfg_home = tmp.path() / "cfg";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = cfg_home;
  opts.find_exe = [](const std::string& n) { return n == "goose" ? "/usr/bin/goose" : ""; };

  auto r = llm::connect_mcp_client(proj, "goose", opts, false);
  REQUIRE(r);
  CHECK_FALSE(std::filesystem::exists(proj / ".mcp.json"));
  CHECK(core::contains(r->next_step, "goose configure"));
  CHECK(r->tier_name == "mcp_goose");

  // Claude Code's .mcp.json does not make Goose look connected.
  REQUIRE(llm::connect_mcp_client(proj, "claude", opts, false));
  auto clients = llm::discover_clients(opts);
  auto goose = std::find_if(clients.begin(), clients.end(), [](const llm::DiscoveredClient& c) { return c.id == "goose"; });
  REQUIRE(goose != clients.end());
  CHECK(goose->found);
  CHECK_FALSE(goose->connected);

  test::write(cfg_home / "goose" / "config.yaml",
              "extensions:\n  karkas:\n    cmd: karkas\n    args: [\"--project\", \"" + core::normalize(proj).string() + "\", \"mcp\"]\n");
  clients = llm::discover_clients(opts);
  goose = std::find_if(clients.begin(), clients.end(), [](const llm::DiscoveredClient& c) { return c.id == "goose"; });
  CHECK(goose->connected);
}

TEST_CASE("discover: add_api_tier and connect_mcp_client(switch_mode=false) allow mixing API and MCP per level") {
  test::TempDir tmp{"mix_levels"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n[agents]\nmode = \"api\"\n");

  auto ds = llm::api_from_preset("deepseek");
  REQUIRE(ds);
  REQUIRE(llm::add_api_tier(proj, "deepseek", *ds));

  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  auto mc = llm::connect_mcp_client(proj, "agy", env, false);
  REQUIRE_MESSAGE(mc, (mc ? "" : mc.error().str()));
  CHECK(mc->tier_name == "mcp_agy");

  auto cfg = core::load_config(proj);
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
  test::TempDir tmp{"disconnect_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // A server of the user's own in opencode.json stays.
  test::write(proj / "opencode.json", R"({"$schema":"https://opencode.ai/config.json","mcp":{"other":{"type":"local","command":["foo"]}}})");
  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" || n == "opencode" ? "/usr/local/bin/" + n : std::string(); };
  REQUIRE(llm::connect_mcp_client(proj, "opencode", env));
  for (auto [sec, key] : {std::pair{"mcp.roles", "architect"}, {"mcp.levels", "2"}, {"mcp.blocks", "game.flow"}, {"roles", "tester"}}) {
    REQUIRE(core::write_config_value(proj, sec, key, std::string("mcp_opencode")));
  }
  REQUIRE(core::write_config_value(proj, "mcp.roles", "worker", std::string("cheap")));
  REQUIRE(core::write_config_value(proj, "agents", "launch", std::string("opencode")));
  // Cursor's file held karkas only: it goes, and so does the folder connect made for it.
  REQUIRE(llm::connect_mcp_client(proj, "cursor", env, false));

  auto r = llm::disconnect_mcp_client(proj, "opencode", env);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->tier_name == "mcp_opencode");
  auto j = json::parse(test::read(proj / "opencode.json"));
  CHECK(j["mcp"].contains("other"));
  CHECK_FALSE(j["mcp"].contains("karkas"));
  auto cfg = core::load_config(proj);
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
  llm::DiscoverOptions o = env;
  o.project_root = proj;
  for (const auto& c : llm::discover_clients(o)) {
    if (c.id == "opencode") CHECK_FALSE(c.connected);
  }
  CHECK(r->next_step.empty());

  REQUIRE(llm::disconnect_mcp_client(proj, "cursor", env));
  CHECK_FALSE(std::filesystem::exists(proj / ".cursor"));
  CHECK_FALSE(core::load_config(proj)->tier("mcp_cursor"));

  // Codex keeps it in TOML.
  test::write(proj / ".codex" / "config.toml", "model = \"o3\"\n");
  REQUIRE(llm::connect_mcp_client(proj, "codex", env, false));
  REQUIRE(llm::disconnect_mcp_client(proj, "codex", env));
  auto ct = test::read(proj / ".codex" / "config.toml");
  CHECK_FALSE(core::contains(ct, "karkas"));
  CHECK(core::contains(ct, "model = \"o3\""));
}

TEST_CASE("discover: disconnect_api takes out every tier of the AI and the pins that named them, and nothing else") {
  test::TempDir tmp{"disconnect_api"};
  auto proj = tmp.path();
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  auto ds = llm::api_from_preset("deepseek");
  REQUIRE(ds);
  REQUIRE(llm::apply_api_preset(proj, *ds));         // strong, medium, cheap
  REQUIRE(llm::add_api_tier(proj, "deepseek", *ds));  // and one more, by name
  auto oll = llm::api_from_preset("ollama");
  REQUIRE(oll);
  REQUIRE(llm::add_api_tier(proj, "local", *oll));    // another AI stays
  REQUIRE(core::write_config_value(proj, "roles", "architect", std::string("deepseek")));
  REQUIRE(core::write_config_value(proj, "levels", "2", std::string("strong")));
  REQUIRE(core::write_config_value(proj, "mcp.blocks", "game.flow", std::string("cheap")));
  REQUIRE(core::write_config_value(proj, "roles", "tester", std::string("local")));

  auto r = llm::disconnect_api(proj, *ds);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->tiers == std::vector<std::string>{"cheap", "deepseek", "medium", "strong"});
  CHECK(r->unpinned.size() == 3);
  CHECK(core::contains(r->summary, "DeepSeek"));
  auto cfg = core::load_config(proj);
  REQUIRE(cfg);
  for (const char* t : {"strong", "medium", "cheap", "deepseek"}) CHECK_MESSAGE(cfg->tier(t) == nullptr, t);
  CHECK(cfg->tier("local") != nullptr);
  CHECK(cfg->api_maps.roles.at("tester") == "local");
  CHECK(cfg->api_maps.roles.at("architect") != "deepseek");
  CHECK_FALSE(cfg->api_maps.levels.contains(2));
  CHECK_FALSE(cfg->mcp_maps.block_tiers.contains("game.flow"));
  // Nothing of it is left: it says so.
  CHECK_FALSE(llm::disconnect_api(proj, *ds));
}

TEST_CASE("discover: disconnect_mcp_client leaves what serves another project, and names what the client registered itself") {
  test::TempDir tmp{"disconnect_other"};
  auto home = tmp.path() / "home";
  auto a = tmp.path() / "a";
  auto b = tmp.path() / "b";
  std::filesystem::create_directories(a);
  std::filesystem::create_directories(b);
  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? std::string("/usr/local/bin/karkas") : std::string(); };
  // Antigravity's config is global and serves b now: a's disconnect takes a's tier only.
  REQUIRE(llm::connect_mcp_client(a, "agy", env, false));
  REQUIRE(llm::connect_mcp_client(b, "agy", env, false));
  auto r = llm::disconnect_mcp_client(a, "agy", env);
  REQUIRE(r);
  auto ja = json::parse(test::read(home / ".gemini" / "config" / "mcp_config.json"));
  CHECK(ja["mcpServers"]["karkas"]["args"][1] == core::normalize(b).string());
  CHECK(core::load_config(a)->tier("mcp_agy") == nullptr);
  CHECK(core::load_config(b)->tier("mcp_agy") != nullptr);

  // `claude mcp add` wrote ~/.claude.json: Karkas does not edit that file, it says how to remove it.
  test::write(home / ".claude.json", R"({"mcpServers":{"karkas":{"command":"karkas","args":["mcp"]}}})");
  REQUIRE(llm::connect_mcp_client(a, "claude", env, false));
  REQUIRE(core::write_config_value(a, "agents", "client", std::string("claude")));
  auto rc = llm::disconnect_mcp_client(a, "claude", env);
  REQUIRE(rc);
  CHECK_FALSE(std::filesystem::exists(a / ".mcp.json"));
  CHECK(core::load_config(a)->mcp_client == "any");
  CHECK_MESSAGE(core::contains(rc->next_step, "claude mcp remove karkas"), rc->next_step);
  CHECK_FALSE(llm::disconnect_mcp_client(a, "nope", env));
}

TEST_CASE("discover: an entry that cannot start Karkas is told apart from a connection, and Karkas repairs its own (ADR 0084)") {
  test::TempDir tmp{"dead_entry"};
  const auto home = tmp.path() / "home";
  const auto proj = core::normalize(tmp.path() / "proj");
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  std::string karkas = "/usr/local/bin/karkas";
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  opts.find_exe = [&](const std::string& n) { return n == "karkas" ? karkas : n == "agy" || n == "opencode" ? "/usr/local/bin/" + n : std::string(); };
  REQUIRE(llm::connect_mcp_client(proj, "agy", opts, true));
  REQUIRE(llm::connect_mcp_client(proj, "opencode", opts, true));
  const auto agy_file = home / ".gemini" / "config" / "mcp_config.json";
  const auto oc_file = proj / "opencode.json";
  auto client = [&](const std::string& id) {
    for (const auto& c : llm::discover_clients(opts)) {
      if (c.id == id) return c;
    }
    return llm::DiscoveredClient{};
  };
  const auto cfg = *core::load_config(proj);
  CHECK(client("agy").dead_command.empty());
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(llm::repair_mcp_entries(proj, opts).empty());  // nothing to do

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
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::McpNoClient);
  const auto issues = core::join(h.issues, "\n");
  CHECK_MESSAGE(core::contains(issues, "Antigravity cannot start Karkas"), issues);
  CHECK(core::contains(issues, "karkas ai connect agy"));

  // A Karkas that was moved or deleted: the entries of this project get the path of the one that runs.
  karkas = "/opt/new/karkas";
  const std::string gone = (tmp.path() / "karkas-0.2" / "karkas").string();
  set_command(agy_file, "mcpServers", gone);
  set_command(oc_file, "mcp", gone);
  auto j = json::parse(test::read(agy_file));
  j["mcpServers"]["other"] = {{"command", "foo"}};
  j["theme"] = "dark";
  test::write(agy_file, j.dump(2));
  auto fixed = llm::repair_mcp_entries(proj, opts);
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
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);

  // Codex keeps it in TOML.
  REQUIRE(llm::connect_mcp_client(proj, "codex", opts, false));
  const auto codex_file = proj / ".codex" / "config.toml";
  test::write(codex_file, "[mcp_servers.karkas]\ncommand = " + json(gone).dump() + "\nargs = []\n");
  CHECK(client("codex").dead_command == gone);
  REQUIRE(llm::repair_mcp_entries(proj, opts).size() == 1);
  CHECK(client("codex").dead_command.empty());

  // Claude Code's hook starts the same program (ADR 0087); one the user took out stays out.
  REQUIRE(llm::connect_mcp_client(proj, "claude", opts, false));
  const auto hook_file = proj / ".claude" / "settings.json";
  const auto gone_hook = std::filesystem::path(gone).generic_string();  // as the hook names a program, on Windows too
  test::write(hook_file, core::replace_all(test::read(hook_file), karkas, gone_hook));
  set_command(proj / ".mcp.json", "mcpServers", gone);
  CHECK_FALSE(llm::repair_mcp_entries(proj, opts).empty());
  CHECK(core::contains(test::read(hook_file), karkas));
  CHECK_FALSE(core::contains(test::read(hook_file), gone_hook));
  std::filesystem::remove(hook_file);
  set_command(proj / ".mcp.json", "mcpServers", gone);
  CHECK_FALSE(llm::repair_mcp_entries(proj, opts).empty());
  CHECK_FALSE(std::filesystem::exists(hook_file));

  // Another project's entry and one the user wrote without a project are not Karkas's to change.
  test::write(agy_file, json{{"mcpServers", {{"karkas", {{"command", gone}, {"args", {"--project", "/elsewhere", "mcp"}}}}}}}.dump());
  CHECK(llm::repair_mcp_entries(proj, opts).empty());
  test::write(agy_file, json{{"mcpServers", {{"karkas", {{"command", gone}, {"args", {"mcp"}}}}}}}.dump());
  CHECK(client("agy").dead_command == gone);
  CHECK(llm::repair_mcp_entries(proj, opts).empty());
  CHECK(core::contains(test::read(agy_file), json(gone).dump()));
}

TEST_CASE("discover: OpenCode's own config in ~/.config, with comments and its servers one level down (ADR 0084)") {
  test::TempDir tmp{"opencode_cfg"};
  const auto home = tmp.path() / "home";
  const auto proj = core::normalize(tmp.path() / "proj");
  std::filesystem::create_directories(proj);
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "AppData";  // Windows: %APPDATA%, where OpenCode does not look
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? std::string("/usr/local/bin/karkas") : std::string(); };
  auto opencode = [&] {
    for (const auto& c : llm::discover_clients(opts)) {
      if (c.id == "opencode") return c;
    }
    return llm::DiscoveredClient{};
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
  REQUIRE(llm::connect_mcp_client(proj, "opencode", opts, false));
  auto j = json::parse(test::read(proj / "opencode.json"));
  CHECK(j["mcp"]["servers"]["karkas"]["command"][0] == "/usr/local/bin/karkas");
  CHECK_FALSE(j["mcp"].contains("karkas"));
  REQUIRE(llm::disconnect_mcp_client(proj, "opencode", opts));
  CHECK_FALSE(opencode().connected);
}
