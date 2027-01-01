#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/block_ai.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/config.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("config: appendix E example parses") {
  project::Config cfg;
  auto r = project::apply_config_text(cfg, R"([project]
lang      = "cpp"
build_dir = "out"
cmake_args = "-DBUILD_TESTS=ON -DX=1"
[test]
command = "build/test/blobbytest"
block_command = "build/test/blobbytest --run_test={block}"
[models.strong]
provider = "anthropic"
model    = "claude-opus-5-5"
[models.local]
provider = "openai_compat"
base_url = "http://localhost:11434/v1"
model    = "qwen"
[roles]
worker = "auto"
[routing]
cheap_max = 2
[limits]
max_steps_worker = 30
[cache]
ttl = "1h"
[prices]
"claude-opus-5-5" = { input = 15.0, output = 75.0 }
cache_read = 0.2
[gui]
editor_command = "kitty -e nvim +{line} {file}"
)",
                             "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.build_dir == "out");
  CHECK(cfg.cmake_args == "-DBUILD_TESTS=ON -DX=1");
  CHECK(cfg.test_command == "build/test/blobbytest");
  CHECK(cfg.test_block_command == "build/test/blobbytest --run_test={block}");
  CHECK(cfg.tier("strong")->model == "claude-opus-5-5");
  CHECK(cfg.tier("local")->provider == "openai_compat");
  CHECK(cfg.cheap_max == 2);
  CHECK(cfg.max_steps_worker == 30);
  CHECK(cfg.cache_ttl == "1h");
  CHECK(cfg.prices["claude-opus-5-5"].output == doctest::Approx(75.0));
  CHECK(cfg.cache_read == doctest::Approx(0.2));
  CHECK(cfg.roles["worker"] == "auto");
  CHECK(cfg.editor_command == "kitty -e nvim +{line} {file}");
}

TEST_CASE("config: syntax errors carry file and line") {
  project::Config cfg;
  auto r = project::apply_config_text(cfg, "[limits]\nmax_steps_worker = = 3\n", "karkas.toml");
  REQUIRE_FALSE(r);
  CHECK(r.error().loc.file == "karkas.toml");
  CHECK(r.error().loc.line == 2);
  auto bad = project::apply_config_text(cfg, "[cache]\nttl = \"2h\"\n", "k.toml");
  CHECK_FALSE(bad);
}

TEST_CASE("config: builds and tests have no time limit, only one for their silence (ADR 0100)") {
  project::Config cfg;
  CHECK(cfg.silence_s == 600);
  // Each project got the two limits of before from its template, chosen by nobody: they are read no more.
  REQUIRE(project::apply_config_text(cfg, "[limits]\nbuild_timeout_s = 300\ntest_timeout_s = 120\n", "karkas.toml"));
  CHECK(cfg.silence_s == 600);
  REQUIRE(project::apply_config_text(cfg, "[limits]\nsilence_s = 45\n", "karkas.toml"));
  CHECK(cfg.silence_s == 45);
}

TEST_CASE("config: api_key_env takes a variable's name, never the key itself (ADR 0057)") {
  for (const char* name : {"DEEPSEEK_API_KEY", "OPENAI_API_KEY", "GEMINI_API_KEY", "MY_LLM_KEY2", "_X",
                           "OPENAI_COMPATIBLE_PROVIDER_API_KEY"}) {
    CHECK_MESSAGE(project::is_env_var_name(name), name);
    CHECK_FALSE(project::looks_like_secret(name));
  }
  for (const char* key : {"sk-abc123", "sk-ant-api03-AbCdEf0123456789", "sk-or-v1-0123456789abcdef", "gsk_0123456789abcdefXYZ",
                          "xai-ABCDEF0123", "AIzaSyD0123456789abcdefghijklmnopqrstu", "AKIAIOSFODNN7EXAMPLE",
                          "hf_abcdefABCDEF0123456789", "a1b2c3d4e5f6a7b8c9d0e1f2a3b4c5d6", "A1B2C3D4E5F6A7B8C9D0E1F2"}) {
    CHECK_MESSAGE(project::looks_like_secret(key), key);
    CHECK_FALSE(project::is_env_var_name(key));
  }
  CHECK_FALSE(project::is_env_var_name("my_key"));  // not a secret, but not a name of capitals either
  CHECK_FALSE(project::looks_like_secret("my_key"));
  CHECK_FALSE(project::is_env_var_name("2KEY"));
  CHECK_FALSE(project::is_env_var_name(""));

  // Loaded: the value is dropped (not kept even in memory), the tier says why, without the value.
  const std::string secret = "sk-0123456789abcdefSECRET";
  project::Config cfg;
  auto r = project::apply_config_text(cfg, "[models.strong]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\napi_key_env = \"" +
                                      secret + "\"\n[models.cheap]\nmodel = \"m\"\napi_key_env = \"lower_name\"\n",
                             "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto* t = cfg.tier("strong");
  REQUIRE(t != nullptr);
  CHECK(t->api_key_env.empty());
  CHECK(base::contains(t->key_env_error, "API key itself"));
  CHECK_FALSE(base::contains(t->key_env_error, "0123456789"));
  CHECK(base::contains(cfg.tier("cheap")->key_env_error, "A-Z, 0-9 and _"));

  // Written: refused, and the message does not repeat it.
  auto w = project::set_config_value("[models.strong]\nmodel = \"m\"\n", "models.strong", "api_key_env", secret);
  REQUIRE_FALSE(w);
  CHECK_FALSE(base::contains(w.error().str(), "0123456789"));
  CHECK(project::set_config_value("", "models.strong", "api_key_env", std::string("DEEPSEEK_API_KEY")));
  CHECK(project::set_config_value("[models.strong]\napi_key_env = \"X\"\n", "models.strong", "api_key_env", std::nullopt));
}

TEST_CASE("config: models pinned per level and per block (ADR 0011)") {
  project::Config cfg;
  auto r = project::apply_config_text(cfg, R"([models.local]
provider    = "openai_compat"
model       = "qwen3-coder"
base_url    = "http://localhost:11434/v1"
api_key_env = "LOCAL_KEY"

[levels]
0 = "strong"
2 = "cheap"

[blocks]
"game" = "local"
"game.flow.timer" = "medium"
)", "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.tier("local")->key_env() == "LOCAL_KEY");
  CHECK(project::ModelTier{}.key_env() == "ANTHROPIC_API_KEY");
  CHECK(project::block_level("") == 0);
  CHECK(project::block_level("root") == 0);
  CHECK(project::block_level("world.bird") == 2);
  CHECK(cfg.pin("root").tier == "strong");
  CHECK(cfg.pin("root").by == "level 0");
  CHECK(cfg.pin("world").tier.empty());  // level 1: nothing pinned
  CHECK(cfg.pin("world.bird").tier == "cheap");
  CHECK(cfg.pin("game").by == "block game");
  CHECK(cfg.pin("game.flow").tier == "local");  // inside game: the block beats the level
  CHECK(cfg.pin("game.flow.timer").tier == "medium");  // the longest path wins
  CHECK(cfg.pin("gamepad").tier.empty());  // a prefix of the name is not an ancestor
  project::Config bad;
  CHECK_FALSE(project::apply_config_text(bad, "[levels]\ntop = \"strong\"\n", "k.toml"));
  CHECK_FALSE(project::apply_config_text(bad, "[blocks]\n\"Game\" = \"strong\"\n", "k.toml"));
  // [levels] pin the deciding roles; the work on a leaf goes by [roles] and routing unless
  // [routing] levels_for = "all" (ADR 0026). [blocks] pins every role.
  CHECK(cfg.pin("world.bird", "worker").tier.empty());
  CHECK(cfg.pin("world.bird", "ask").tier == "cheap");
  // The formulas of a leaf are work on it too: a level pinned to a strong model would make them the dearest thing of all (ADR 0095).
  for (const char* role : {"marker", "critic", "linker"}) {
    CHECK(cfg.pin("world.bird", role).tier.empty());
    CHECK(cfg.pin("game.flow.timer", role).tier == "medium");
  }
  CHECK(cfg.pin("", "librarian").tier.empty());
  CHECK(cfg.pin("game.flow.timer", "tester").tier == "medium");
  project::Config all;
  REQUIRE(project::apply_config_text(all, "[levels]\n2 = \"cheap\"\n[routing]\nlevels_for = \"all\"\n", "k.toml"));
  CHECK(all.pin("world.bird", "worker").tier == "cheap");
  CHECK_FALSE(project::apply_config_text(bad, "[routing]\nlevels_for = \"leaves\"\n", "k.toml"));
}

TEST_CASE("config: how much a model thinks: the task, the block, its level, the role, the AI (ADR 0109)") {
  project::Config cfg;
  auto r = project::apply_config_text(cfg, R"([models.strong]
effort = "medium"
[effort]
worker = "low"
[effort.levels]
0 = "xhigh"
1 = "high"
[effort.blocks]
"game.flow" = "max"
)", "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.effort("game.flow.jump", "worker", "strong") == "max");  // the block, with everything inside it
  CHECK(cfg.effort("game.flower", "worker", "strong") == "low");     // another block whose name only begins like it
  CHECK(cfg.effort("game", "navigator", "strong") == "high");
  CHECK(cfg.effort("root", "orchestrator", "strong") == "xhigh");
  CHECK(cfg.effort("game", "worker", "strong") == "low");  // a level speaks for the roles that decide, as with the AIs
  CHECK(cfg.effort("game.ring", "tester", "strong") == "medium");
  CHECK(cfg.effort("game.ring", "tester", "cheap").empty());
  CHECK_FALSE(cfg.role_effort.contains("levels"));
  REQUIRE(project::apply_config_text(cfg, "[effort]\ntask = \"minimal\"\n", "k.toml"));
  CHECK(cfg.effort("game.flow", "worker", "strong") == "minimal");
  REQUIRE(project::apply_config_text(cfg, "[effort]\ntask = \"\"\n[effort.blocks]\n\"game.flow\" = \"\"\n", "k.toml"));
  CHECK(cfg.effort("game.flow", "worker", "strong") == "low");
  CHECK_FALSE(project::apply_config_text(cfg, "[effort.levels]\nfirst = \"low\"\n", "k.toml"));
}

TEST_CASE("config: a place names an AI with another of its models, and the task goes before every place (ADR 0109)") {
  project::Config cfg;
  auto r = project::apply_config_text(cfg, R"([agents]
mode = "mcp"
[models.claude]
provider = "mcp"
client = "claude"
effort = "high"
[models.local]
provider = "openai_compat"
model = "qwen3"
base_url = "http://127.0.0.1:11434/v1"
[mcp.roles]
worker = "claude:sonnet"
tester = "nobody:haiku"
[mcp.blocks]
"game.flow" = "local:qwen3-coder:30b"
)", "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto* sonnet = cfg.tier("claude:sonnet");
  REQUIRE(sonnet != nullptr);
  CHECK(sonnet->model == "sonnet");
  CHECK(sonnet->bound_client() == "claude");
  CHECK(sonnet->effort == "high");
  CHECK(sonnet->of == "claude");
  CHECK(cfg.tier("claude")->model.empty());  // the AI itself stays as it is
  CHECK(cfg.tier("claude")->of.empty());
  REQUIRE(cfg.tier("local:qwen3-coder:30b") != nullptr);  // the name of a model may hold a colon
  CHECK(cfg.tier("local:qwen3-coder:30b")->model == "qwen3-coder:30b");
  CHECK(cfg.tier("nobody:haiku") == nullptr);
  CHECK(cfg.pin("game.flow", "worker").tier == "local:qwen3-coder:30b");
  CHECK(project::with_model("claude", "opus") == "claude:opus");
  CHECK(project::with_model("claude", "") == "claude");

  REQUIRE(project::apply_config_text(cfg, "[mcp.routing]\ntask = \"claude:opus\"\n[mcp.roles]\nworker = \"claude\"\n", "k.toml"));
  CHECK(cfg.pin("game.flow", "worker").tier == "claude:opus");
  CHECK(cfg.pin("", "assistant").tier == "claude:opus");
  CHECK(cfg.assistant_tier() == "claude:opus");
  REQUIRE(cfg.tier("claude:opus") != nullptr);
  CHECK(cfg.tier("claude:sonnet") == nullptr);  // no place names it any more
  REQUIRE(project::apply_config_text(cfg, "[mcp.routing]\ntask = \"\"\n", "k.toml"));
  CHECK(cfg.pin("game.flow", "worker").tier == "local:qwen3-coder:30b");
  CHECK(cfg.task_tier.empty());
}

TEST_CASE("config: escalation chain and reasoning effort per role (ADR 0020)") {
  project::Config cfg;
  CHECK(cfg.escalate.empty());
  auto r = project::apply_config_text(cfg, R"([routing]
escalate = ["deepseek_flash", "deepseek"]

[effort]
orchestrator = "low"
navigator    = "low"
)", "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.escalate == std::vector<std::string>{"deepseek_flash", "deepseek"});
  CHECK(cfg.role_effort.at("orchestrator") == "low");
  CHECK(cfg.role_effort.at("navigator") == "low");
  CHECK_FALSE(cfg.role_effort.contains("worker"));
  CHECK_FALSE(cfg.auto_approve);
  REQUIRE(project::apply_config_text(cfg, "[agents]\nauto_approve = true\n", "k.toml"));
  CHECK(cfg.auto_approve);
  REQUIRE(project::apply_config_text(cfg, "[agents]\nauto_approve = \"false\"\n", "k.toml"));
  CHECK_FALSE(cfg.auto_approve);
}

TEST_CASE("config: set_config_value edits one key and keeps the rest") {
  std::string text = "# my settings\n[models.strong]\nmodel = \"claude-opus-5-5\"  # best\n\n[roles]\nworker = \"auto\"\n";
  auto a = project::set_config_value(text, "levels", "1", "strong");
  REQUIRE(a);
  CHECK(*a == text + "\n[levels]\n1 = \"strong\"\n");
  auto b = project::set_config_value(*a, "blocks", "world.pickups", "cheap");
  REQUIRE(b);
  CHECK(base::contains(*b, "[blocks]\n\"world.pickups\" = \"cheap\"\n"));
  auto c = project::set_config_value(*b, "roles", "tester", "medium");
  REQUIRE(c);
  CHECK(base::contains(*c, "[roles]\nworker = \"auto\"\ntester = \"medium\"\n"));
  auto d = project::set_config_value(*c, "blocks", "world.pickups", "strong");
  REQUIRE(d);
  CHECK(base::contains(*d, "\"world.pickups\" = \"strong\""));
  CHECK_FALSE(base::contains(*d, "cheap"));
  auto e = project::set_config_value(*d, "blocks", "world.pickups", std::nullopt);
  REQUIRE(e);
  CHECK_FALSE(base::contains(*e, "world.pickups"));
  CHECK(base::contains(*e, "# my settings\n"));
  CHECK(base::contains(*e, "# best"));
  auto f = project::set_config_value(*e, "models.local", "model", "say \"hi\"");
  REQUIRE(f);
  project::Config cfg;
  REQUIRE(project::apply_config_text(cfg, *f, "k.toml"));
  CHECK(cfg.tier("local")->model == "say \"hi\"");
  auto g = project::remove_config_section(*f, "models.local");
  CHECK_FALSE(base::contains(g, "local"));
  CHECK(base::contains(g, "[roles]"));
  CHECK_FALSE(project::set_config_value(text, "levels", "top", "strong"));  // invalid result is refused
}

TEST_CASE("config: a new key stands under its header or its commented line, not after the comments that follow the section (ADR 0082)") {
  // karkas init writes [test] with the command commented out, then the comments of the models.
  const std::string text =
      "[project]\nlang = \"python\"\n# run_command   = \"python3 main.py\"\n\n[test]\n# command = \"pytest\"\n\n"
      "# --- Models ---\n# [models.strong]\n# model = \"x\"\n\n[roles]\nworker = \"auto\"\n";
  auto a = project::set_config_value(text, "test", "command", "pytest");
  REQUIRE(a);
  CHECK(base::contains(*a, "[test]\n# command = \"pytest\"\ncommand = \"pytest\"\n\n# --- Models ---"));
  auto b = project::set_config_value(text, "project", "run_command", "python3 game.py");
  REQUIRE(b);
  CHECK(base::contains(*b, "# run_command   = \"python3 main.py\"\nrun_command = \"python3 game.py\"\n"));
  auto c = project::set_config_value(text, "project", "build_command", "make");
  REQUIRE(c);
  CHECK(base::contains(*c, "lang = \"python\"\nbuild_command = \"make\"\n# run_command"));
  // A section of comments only: the key goes right under the header.
  auto d = project::set_config_value("[agents]\n# mode = \"api\"\n# the rest\n", "agents", "launch", "auto");
  REQUIRE(d);
  CHECK(*d == "[agents]\nlaunch = \"auto\"\n# mode = \"api\"\n# the rest\n");
  // An example after an empty line is about another section: the key stays with the settings.
  auto e = project::set_config_value("[models.strong]\nmodel = \"m\"\n\n# Example:\n# effort = \"high\"\n", "models.strong", "effort", "low");
  REQUIRE(e);
  CHECK(*e == "[models.strong]\nmodel = \"m\"\neffort = \"low\"\n\n# Example:\n# effort = \"high\"\n");
}

TEST_CASE("config: [project] run_command, written with quotes and read back (ADR 0037)") {
  auto t = project::set_config_value("[project]\nbuild_dir = \"build\"\n", "project", "run_command", R"(build/game --name "Player 1")");
  REQUIRE(t);
  project::Config cfg;
  REQUIRE(project::apply_config_text(cfg, *t, "k.toml"));
  CHECK(cfg.run_command == R"(build/game --name "Player 1")");
  CHECK(cfg.build_dir == "build");
  CHECK(project::Config{}.run_command.empty());
}

TEST_CASE("config: [agents] mode picks the model maps of that mode, both are kept (ADR 0024)") {
  project::Config c;
  REQUIRE(project::apply_config_text(c, R"(
[levels]
1 = "deepseek_flash"
[roles]
orchestrator = "deepseek"
[routing]
escalate = ["deepseek_flash", "deepseek"]
[mcp.levels]
1 = "cheap"
[mcp.roles]
orchestrator = "strong"
[mcp.blocks]
"game.flow" = "medium"
[mcp.routing]
escalate = ["cheap", "medium", "strong"]
)",
                            "karkas.toml"));
  CHECK(c.agents_mode == "api");
  CHECK(c.levels.at(1) == "deepseek_flash");
  CHECK(c.roles.at("orchestrator") == "deepseek");
  CHECK(c.escalate == std::vector<std::string>{"deepseek_flash", "deepseek"});
  CHECK(c.map_section("levels") == "levels");
  CHECK(c.mcp_maps.levels.at(1) == "cheap");
  // The project file switches the mode: the MCP maps become the active ones.
  REQUIRE(project::apply_config_text(c, "[agents]\nmode = \"mcp\"\n", "karkas.toml"));
  CHECK(c.mcp());
  CHECK(c.levels.at(1) == "cheap");
  CHECK(c.roles.at("orchestrator") == "strong");
  CHECK(c.roles.at("navigator") == "medium");  // a role the MCP maps leave out keeps its default
  CHECK(c.block_tiers.at("game.flow") == "medium");
  CHECK(c.escalate == std::vector<std::string>{"cheap", "medium", "strong"});
  CHECK(c.api_maps.levels.at(1) == "deepseek_flash");  // the API maps stay for the switch back
  CHECK(c.map_section("levels") == "mcp.levels");
  CHECK(c.pin("game.flow").tier == "medium");
  project::Config bad;
  CHECK_FALSE(project::apply_config_text(bad, "[agents]\nmode = \"sampling\"\n", "karkas.toml"));
  // The GUI writes the maps of a mode into its own section.
  auto text = project::set_config_value("[agents]\nmode = \"mcp\"\n", "mcp.levels", "2", std::string("cheap"));
  REQUIRE(text);
  CHECK(base::contains(*text, "[mcp.levels]\n2 = \"cheap\""));
}

TEST_CASE("config: the client of the agents' turns starts by itself unless a file says otherwise (ADR 0075)") {
  kk::test::TempDir d{"launch_default"};
  setenv("XDG_CONFIG_HOME", (d.path() / "user").string().c_str(), 1);
  auto with = [&](const std::string& line) {
    kk::test::write(d / "karkas.toml", "[agents]\nmode = \"mcp\"\n" + line);
    auto c = project::load_config(d.path());
    REQUIRE(c);
    return c->mcp_launch;
  };
  CHECK(with("") == "auto");
  CHECK(with("launch = true\n") == "auto");
  CHECK(with("launch = false\n").empty());
  CHECK(with("launch = \"on\"\n") == "auto");
  CHECK(with("launch = \"off\"\n").empty());
  CHECK(with("launch = \"\"\n").empty());  // how the choice "no" was written before
  CHECK(with("launch = \"claude\"\n") == "claude");
  CHECK(with("launch = \"agy\"\n") == "agy");
  // The user's own file counts for every project.
  kk::test::write(d / "user/karkas/config.toml", "[agents]\nlaunch = \"off\"\n");
  CHECK(with("").empty());
  CHECK(with("launch = \"auto\"\n") == "auto");
  unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("config: in mode mcp a tier nobody defined is the client's (ADR 0055, ADR 0086)") {
  project::Config c;
  c.models["cheap"] = {"openai_compat", "m", "", "", "auto", "", ""};
  CHECK_FALSE(c.role_tier("strong"));  // mode api: nothing to call
  CHECK(c.role_tier("cheap")->model == "m");
  c.agents_mode = "mcp";
  auto any = c.role_tier("strong");
  REQUIRE(any);
  CHECK(any->is_mcp());
  CHECK(any->mcp_client.empty());
  CHECK(any->model == "strong");  // a hint for the client
  c.mcp_client = "claude";
  auto own = c.role_tier("strong");
  REQUIRE(own);
  CHECK(own->bound_client() == "claude");
  CHECK(own->model.empty());  // Claude Code's default
  c.models["mcp_claude"] = {"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};
  CHECK(c.role_tier("medium")->model == "claude-sonnet-5-5");
  CHECK(c.role_tier("cheap")->model == "m");  // a defined one stays
}

TEST_CASE("config: [agents] client and generalized launch modes (ADR 0055)") {
  project::Config c;
  CHECK(c.mcp_client == "any");
  CHECK_FALSE(c.mcp_claude_only());
  REQUIRE(project::apply_config_text(c, R"(
[models.ds]
provider = "openai_compat"
model = "deepseek-reasoner"
base_url = "https://api.deepseek.com/v1"
[roles]
orchestrator = "ds"
[levels]
0 = "ds"
[agents]
mode = "mcp"
client = "any"
launch = "custom"
launch_template = "my-cli --mcp {mcp_config} --model {model} {prompt}"
)",
                            "karkas.toml"));
  CHECK(c.mcp_client == "any");
  CHECK(c.mcp_launch == "custom");
  CHECK(c.mcp_launch_template == "my-cli --mcp {mcp_config} --model {model} {prompt}");
  // Non-Claude project with client = "any": mcp_maps_from_api mirrors the API maps.
  auto fitted = project::mcp_maps_from_api(c);
  CHECK(fitted.roles.at("orchestrator") == "ds");
  CHECK(fitted.levels.at(0) == "ds");

  // client = "claude" restricts to Claude tiers.
  REQUIRE(project::apply_config_text(c, "[agents]\nclient = \"claude\"\n", "karkas.toml"));
  CHECK(c.mcp_claude_only());

  project::Config bad;
  CHECK_FALSE(project::apply_config_text(bad, "[agents]\nclient = \"unknown\"\n", "karkas.toml"));
  CHECK_FALSE(project::apply_config_text(bad, "[agents]\nlaunch = \"bogus\"\n", "karkas.toml"));
}

TEST_CASE("config: the tester and the designer are switched off by [agents], the designer looks by [design] (ADR 0093)") {
  project::Config cfg;
  CHECK(cfg.tester_on);
  CHECK(cfg.designer_on);
  CHECK(cfg.roles.at("designer") == "medium");
  CHECK(cfg.mcp_maps.roles.at("designer") == "medium");
  CHECK(cfg.max_steps_designer == 12);
  REQUIRE(project::apply_config_text(cfg, "[agents]\ntester = false\ndesigner = \"false\"\n", "k.toml"));
  CHECK_FALSE(cfg.tester_on);
  CHECK_FALSE(cfg.designer_on);
  REQUIRE(project::apply_config_text(cfg, "[agents]\ntester = \"true\"\ndesigner = true\n"
                                 "[design]\nscreenshot_command = \"build/app --shot {out}\"\nbrowser = \"/opt/chrome/chrome\"\n"
                                 "[limits]\nmax_steps_designer = 6\n[roles]\ndesigner = \"strong\"\n",
                                 "k.toml"));
  CHECK(cfg.tester_on);
  CHECK(cfg.designer_on);
  CHECK(cfg.design_command == "build/app --shot {out}");
  CHECK(cfg.design_browser == "/opt/chrome/chrome");
  CHECK(cfg.max_steps_designer == 6);
  CHECK(cfg.roles.at("designer") == "strong");
}

TEST_CASE("config: the formulas of the parts and the evidence of the tests have their sections (ADR 0095)") {
  project::Config cfg;
  CHECK(cfg.spec.critic_rounds == 0);
  CHECK(cfg.spec.budget_usd == 0.0);
  CHECK(cfg.spec.worker_says);
  CHECK(cfg.evidence.mutants == 20);
  CHECK(cfg.evidence.coverage_command.empty());
  REQUIRE(project::apply_config_text(cfg, "[spec]\ncritic_rounds = 2\nbudget_usd = 2\nbudget_tokens = 200000\nslice_tokens = 9000\nworker_says = false\n"
                                 "min_score = 0.25\nfog = 1\nfind = false\nfind_from = 0.1\nlocalize = true\n[evidence]\nbuild_command = \"make cov\"\nlist_command = \"ls t\"\n"
                                 "coverage_command = \"t/run {test} {out}\"\nhome_lines = 5\nmutants = 4\n",
                                 "k.toml"));
  CHECK(cfg.spec.critic_rounds == 2);
  CHECK(cfg.spec.budget_usd == doctest::Approx(2.0));
  CHECK(cfg.spec.budget_tokens == 200000);
  CHECK(cfg.spec.slice_tokens == 9000);
  CHECK_FALSE(cfg.spec.worker_says);
  CHECK(cfg.spec.min_score == doctest::Approx(0.25));
  CHECK(cfg.spec.fog == 1);
  CHECK_FALSE(cfg.spec.find);
  CHECK(cfg.spec.find_from == doctest::Approx(0.1));
  CHECK(cfg.spec.localize);
  CHECK(cfg.evidence.build_command == "make cov");
  CHECK(cfg.evidence.list_command == "ls t");
  CHECK(cfg.evidence.coverage_command == "t/run {test} {out}");
  CHECK(cfg.evidence.home_lines == 5);
  CHECK(cfg.evidence.mutants == 4);
  CHECK_FALSE(project::apply_config_text(cfg, "[spec]\ncritic_rounds = 3\n", "k.toml"));
}

TEST_CASE("config: the folders with nodes of our own (ADR 0096)") {
  project::Config cfg;
  CHECK(cfg.shop.folders.empty());
  REQUIRE(project::apply_config_text(cfg, "[shop]\nfolders = [\"shop\", \"../ours\"]\n", "k.toml"));
  CHECK(cfg.shop.folders == std::vector<std::string>{"shop", "../ours"});
  REQUIRE(project::apply_config_text(cfg, "[shop]\nfolders = \"one\"\n", "k.toml"));
  CHECK(cfg.shop.folders == std::vector<std::string>{"one"});
  CHECK(cfg.shop.library.starts_with("https://"));
  REQUIRE(project::apply_config_text(cfg, "[shop]\nlibrary = \"\"\n", "k.toml"));
  CHECK(cfg.shop.library.empty());  // off
}

TEST_CASE("config: a model of one's own answers by the schema of its tool, only a server that can hold it to one (ADR 0097)") {
  project::Config cfg;
  REQUIRE(project::apply_config_text(cfg, "[models.own]\nprovider = \"openai_compat\"\nmodel = \"cards\"\nbase_url = \"http://127.0.0.1:8000/v1\"\nanswers = \"schema\"\n[models.cheap]\nmodel = \"m\"\n", "k.toml"));
  CHECK(cfg.models.at("own").by_schema());
  CHECK_FALSE(cfg.models.at("cheap").by_schema());
  const auto odd = project::apply_config_text(cfg, "[models.own]\nanswers = \"grammar\"\n", "k.toml");
  REQUIRE_FALSE(odd);
  CHECK(base::contains(odd.error().message, "[models.own] answers must be \"tools\" or \"schema\", got \"grammar\""));
  // The API of Anthropic takes no such format from Karkas: the setting would be passed over in silence.
  const auto other = project::apply_config_text(cfg, "[models.cheap]\nprovider = \"anthropic\"\nanswers = \"schema\"\n", "k.toml");
  REQUIRE_FALSE(other);
  CHECK(base::contains(other.error().message, "openai_compat"));
}

TEST_CASE("config: the assistant of the chat answers with the AI of the settings (ADR 0098)") {
  const auto tier = [](const std::string& text) {
    project::Config cfg;
    const auto r = project::apply_config_text(cfg, text, "karkas.toml");
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return cfg.assistant_tier();
  };
  const std::string three =
      "[models.strong]\nprovider = \"anthropic\"\nmodel = \"claude-opus-5-6\"\n[models.medium]\nprovider = \"anthropic\"\nmodel = "
      "\"claude-sonnet-5-6\"\n[models.mine]\nprovider = \"openai_compat\"\nmodel = \"m\"\nbase_url = \"http://localhost:1/v1\"\n";
  CHECK(tier(three) == "medium");                                            // the usual three: the middle one
  CHECK(tier(three + "[roles]\norchestrator = \"mine\"\n") == "mine");       // the AI the human chose for the agents
  CHECK(tier(three + "[levels]\n0 = \"strong\"\n") == "strong");             // and the one of the project
  CHECK(tier(three + "[levels]\n0 = \"strong\"\n[roles]\nassistant = \"mine\"\n") == "mine");
  CHECK(tier(three + "[roles]\nassistant = \"auto\"\n") == "medium");
  CHECK(tier("[models.strong]\nprovider = \"anthropic\"\nmodel = \"claude-opus-5-6\"\n") == "strong");  // no middle one
  CHECK(tier(three + "[roles]\norchestrator = \"auto\"\n") == "medium");
  // Mode mcp has roles of its own: a client chosen for the agents is the one of the chat.
  CHECK(tier(three + "[models.mcp_agy]\nprovider = \"mcp\"\nclient = \"agy\"\n[agents]\nmode = \"mcp\"\n[mcp.roles]\norchestrator = \"mcp_agy\"\n") == "mcp_agy");
  project::Config cfg;
  CHECK(cfg.max_steps_assistant == 40);
  REQUIRE(project::apply_config_text(cfg, "[limits]\nmax_steps_assistant = 12\n", "karkas.toml"));
  CHECK(cfg.max_steps_assistant == 12);
}

TEST_CASE("config: the mode says who does the work, a file without it keeps the one it had (ADR 0123)") {
  const auto mode = [](const std::string& text) {
    project::Config cfg;
    const auto r = project::apply_config_text(cfg, text, "karkas.toml");
    return r ? cfg.agents_mode + (cfg.tool() ? " t" : "") + (cfg.mcp() ? " m" : "") : r.error().message;
  };
  CHECK(mode("[agents]\nmode = \"tool\"\n") == "tool t");
  CHECK(mode("[agents]\nmode = \"mcp\"\n") == "mcp m");
  CHECK(mode("[project]\nlang = \"cpp\"\n") == "api");
  CHECK(mode("[agents]\nmode = \"robot\"\n") == "[agents] mode must be \"tool\", \"api\" or \"mcp\", got \"robot\"");
}

TEST_CASE("config: the agents of Karkas are switched off, every project belongs to the AI of the user (ADR 0128)") {
  kk::test::TempDir d{"api_off"};
  const kk::test::Env home("XDG_CONFIG_HOME", (d.path() / "home").string());
  const auto mode = [&](const std::string& text) {
    kk::test::write(d.path() / "karkas.toml", text);
    const auto c = project::load_config(d.path());
    return c ? c->agents_mode : c.error().message;
  };
  CHECK_FALSE(project::own_agents_on());
  CHECK(mode("[agents]\nmode = \"api\"\n") == "tool");
  CHECK(mode("[models.strong]\nprovider = \"anthropic\"\nmodel = \"m\"\n") == "tool");
  CHECK(mode("[agents]\nmode = \"mcp\"\n") == "tool");
  CHECK(mode("[agents]\nmode = \"tool\"\n") == "tool");
  CHECK(mode("[agents]\nmode = \"robot\"\n") == "[agents] mode must be \"tool\", \"api\" or \"mcp\", got \"robot\"");
  // The maps that count are those of this mode, not those the agents behind a client had.
  kk::test::write(d.path() / "karkas.toml", "[agents]\nmode = \"mcp\"\n[blocks]\na = \"codex\"\n[mcp.blocks]\na = \"claude\"\n");
  CHECK(project::load_config(d.path())->block_tiers.at("a") == "codex");
  std::filesystem::remove(d.path() / "karkas.toml");
  CHECK(project::load_config(d.path())->agents_mode == "tool");
  kk::test::write(d.path() / "home/karkas/config.toml", "[agents]\nmode = \"mcp\"\n");  // the user's file, for all projects
  CHECK(project::load_config(d.path())->agents_mode == "tool");
  // What is written in the file stays as it was: the agents come back with the switch.
  CHECK(mode("[agents]\nmode = \"api\"\n") == "tool");
  CHECK(kk::test::read(d.path() / "karkas.toml") == "[agents]\nmode = \"api\"\n");

  // The agents are kept with their tests, and those need the mode.
  const kk::test::OwnAgents on;
  CHECK(project::own_agents_on());
  CHECK(mode("[agents]\nmode = \"api\"\n") == "api");
  CHECK(mode("[agents]\nmode = \"mcp\"\n") == "mcp");
}

TEST_CASE("config: how a program is looked at before its work is called done (ADR 0123)") {
  project::Config cfg;
  CHECK(cfg.done_start);
  CHECK(cfg.done_wait_s == 6);
  REQUIRE(project::apply_config_text(cfg, "[done]\nstart = false\nwait_s = 12\n", "karkas.toml"));
  CHECK_FALSE(cfg.done_start);
  CHECK(cfg.done_wait_s == 12);
}

TEST_CASE("config: a block has an AI of the user as its own, with what is inside it (ADR 0131)") {
  kk::test::TempDir d{"block_ai"};
  const kk::test::Env home("XDG_CONFIG_HOME", (d.path() / "home").string());
  const auto of = [&](const std::string& text, const std::string& block) {
    kk::test::write(d.path() / "karkas.toml", text);
    const auto cfg = project::load_config(d.path());
    REQUIRE(cfg);
    const auto a = project::block_ai(*cfg, block);
    return a ? a->client + "|" + a->model + "|" + a->effort + "|" + a->block : std::string("the one they talk to");
  };
  const std::string chosen = "[blocks]\nshop = \"claude:sonnet\"\n\"shop.cart\" = \"codex\"\n[effort.blocks]\nshop = \"high\"\n";
  CHECK(of(chosen, "shop") == "claude|sonnet|high|shop");
  CHECK(of(chosen, "shop.pay") == "claude|sonnet|high|shop");
  CHECK(of(chosen, "shop.cart.sum") == "codex||high|shop.cart");
  CHECK(of(chosen, "shopping") == "the one they talk to");
  CHECK(of("", "shop") == "the one they talk to");
  // What older projects hold: an AI with a section of its own, and a model of an agent of Karkas.
  CHECK(of("[models.mcp_agy]\nprovider = \"mcp\"\nclient = \"agy\"\nmodel = \"gemini-4-neon-low\"\n[blocks]\nshop = \"mcp_agy\"\n", "shop") == "agy|gemini-4-neon-low||shop");
  CHECK(of("[models.strong]\nprovider = \"anthropic\"\nmodel = \"m\"\n[blocks]\nshop = \"strong\"\n", "shop") == "the one they talk to");
  // A section of an older project that has the name of an AI: the block is given to that AI.
  CHECK(of("[models.gemini]\nprovider = \"openai_compat\"\nmodel = \"g\"\n[blocks]\nshop = \"gemini\"\ncart = \"gemini:pro\"\n", "shop") == "gemini|||shop");
  CHECK(of("[models.gemini]\nprovider = \"openai_compat\"\nmodel = \"g\"\n[blocks]\nshop = \"gemini\"\ncart = \"gemini:pro\"\n", "cart") == "gemini|pro||cart");
  CHECK(of("[models.deepseek]\nprovider = \"openai_compat\"\nmodel = \"g\"\n[blocks]\nshop = \"deepseek\"\n", "shop") == "the one they talk to");
  for (const char* strength : {"strong", "medium", "cheap", "local", "auto"}) CHECK(of(std::string("[blocks]\nshop = \"") + strength + "\"\n", "shop") == "the one they talk to");
}
