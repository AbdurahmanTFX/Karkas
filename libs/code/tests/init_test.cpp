#include <doctest/doctest.h>

#include <algorithm>
#include <nlohmann/json.hpp>

#include "kk/code/init.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/config.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;

TEST_CASE("init: project ids from folder names") {
  CHECK(code::project_id_from("Flappy-Birds") == "flappy_birds");
  CHECK(code::project_id_from("wavkit") == "wavkit");
  CHECK(code::project_id_from("2048") == "");
  CHECK(code::project_id_from("") == "");
}

TEST_CASE("init: a new folder gets the project frame (lang auto by default, --lang cpp for C++, provider-neutral)") {
  test::TempDir tmp;
  auto root = tmp.path() / "My Game";
  auto r = code::init_project(root, "a tiny arcade game", code::ProjectKind::Auto, "cpp", code::InitOptions{.write_claude = false});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->name == "my_game");
  CHECK_FALSE(r->existing_code);
  CHECK(r->written == std::vector<std::string>{"project.ksl", "karkas.toml", "cmake/user.cmake", ".gitignore", "AGENTS.md"});
  CHECK(core::contains(test::read(root / "AGENTS.md"), "kk_propose_change"));
  // Without Claude Code, CLAUDE.md and .claude/agents/ are not created, and karkas.toml has no hardcoded Claude tiers.
  CHECK_FALSE(fs::exists(root / "CLAUDE.md"));
  CHECK_FALSE(fs::exists(root / ".claude"));
  auto toml_text = test::read(root / "karkas.toml");
  CHECK_FALSE(core::contains(toml_text, "\n[models.strong]"));
  CHECK(core::contains(toml_text, "# --- Models"));
  CHECK(fs::is_directory(root / "blocks"));
  CHECK(fs::is_directory(root / ".karkas"));
  auto s = core::load_schema(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  CHECK(s->project.name == "my_game");
  CHECK(s->project.idea.value == "a tiny arcade game");
  CHECK(s->project.lang.value == "cpp");
  CHECK(core::load_config(root));
  // A second init in the same folder is refused.
  CHECK_FALSE(code::init_project(root));

  // When Claude Code is explicitly requested, both AGENTS.md and CLAUDE.md are written.
  auto cl_root = tmp.path() / "claude_proj";
  auto clr = code::init_project(cl_root, "demo", code::ProjectKind::Auto, "cpp", code::InitOptions{.write_claude = true});
  REQUIRE_MESSAGE(clr, (clr ? "" : clr.error().str()));
  CHECK(fs::exists(cl_root / "AGENTS.md"));
  CHECK(fs::exists(cl_root / "CLAUDE.md"));
  CHECK(core::contains(test::read(cl_root / "CLAUDE.md"), "kk_propose_change"));

  // Empty folder without --lang defaults to `lang auto` with no C++ boilerplate (MLANG-02).
  auto auto_root = tmp.path() / "web_site";
  auto ar = code::init_project(auto_root, "math portal");
  REQUIRE_MESSAGE(ar, (ar ? "" : ar.error().str()));
  CHECK(core::contains(test::read(auto_root / "project.ksl"), "lang    auto\n"));
  CHECK_FALSE(core::contains(test::read(auto_root / "project.ksl"), "cmake-ninja"));
  CHECK_FALSE(fs::exists(auto_root / "cmake" / "user.cmake"));
  CHECK(core::contains(test::read(auto_root / "karkas.toml"), "lang = \"auto\""));
  CHECK(core::load_config(auto_root));

  // Explicit --lang "javascript html css" sets JS test template and skips C++ rules (MLANG-01).
  auto js_root = tmp.path() / "portal";
  auto jr = code::init_project(js_root, "math portal", code::ProjectKind::Auto, "javascript html css");
  REQUIRE_MESSAGE(jr, (jr ? "" : jr.error().str()));
  CHECK(core::contains(test::read(js_root / "project.ksl"), "lang    javascript html css\n"));
  CHECK_FALSE(core::contains(test::read(js_root / "project.ksl"), "Result<T>"));
  CHECK_FALSE(fs::exists(js_root / "cmake" / "user.cmake"));
  CHECK(core::contains(test::read(js_root / "karkas.toml"), "command = \"node --test\""));
  CHECK(core::load_config(js_root));
}

TEST_CASE("init: a folder with code keeps its standard and gets no rules") {
  test::TempDir tmp;
  auto root = tmp.path() / "game";
  fs::create_directories(root / "src");
  test::write(root / "src/main.cpp", "int main() { return 0; }\n");
  test::write(root / "CMakeLists.txt", "set(CMAKE_CXX_STANDARD 17)\n");
  auto r = code::init_project(root);
  REQUIRE(r);
  CHECK(r->existing_code);
  auto text = test::read(root / "project.ksl");
  CHECK(core::contains(text, "std     c++17"));
  CHECK_FALSE(core::contains(text, "rule"));
  CHECK(test::read(root / "src/main.cpp") == "int main() { return 0; }\n");
}

TEST_CASE("init: the agent guide is a managed block of AGENTS.md (and CLAUDE.md when requested)") {
  test::TempDir tmp;
  auto root = tmp.path();
  test::write(root / "AGENTS.md", "# My notes\nbuild with make\n");
  auto a = code::write_agent_guide(root);
  REQUIRE(a);
  CHECK(*a == "updated");
  auto text = test::read(root / "AGENTS.md");
  CHECK(text.starts_with("# My notes\nbuild with make\n\n<!-- karkas:begin"));
  CHECK(core::contains(text, "Schema first"));
  CHECK(text.ends_with("<!-- karkas:end -->\n"));
  // Again: nothing changes; an edited block is replaced, the user's text stays.
  CHECK(*code::write_agent_guide(root) == "unchanged");
  auto edited = core::replace_all(text, "Schema first", "old text");
  test::write(root / "AGENTS.md", edited + "## After\nmore notes\n");
  CHECK(*code::write_agent_guide(root) == "updated");
  auto again = test::read(root / "AGENTS.md");
  CHECK(again == text + "## After\nmore notes\n");
  // Explicit CLAUDE.md target works identically.
  auto ca = code::write_agent_guide(root, "CLAUDE.md");
  REQUIRE(ca);
  CHECK(*ca == "created");
  CHECK(core::contains(test::read(root / "CLAUDE.md"), "Schema first"));
}

TEST_CASE("init: Claude Code subagents follow the model tiers (ADR 0013)") {
  test::TempDir tmp;
  auto root = tmp.path();
  core::Config cfg;
  auto tier = [](std::string provider, std::string model) {
    core::ModelTier t;
    t.provider = std::move(provider);
    t.model = std::move(model);
    return t;
  };
  cfg.models = {{"strong", tier("anthropic", "claude-opus-5-5")},
                {"cheap", tier("anthropic", "claude-haiku-5-5")},
                {"Fast_One", tier("anthropic", "claude-sonnet-5-5")},
                {"local", tier("openai_compat", "qwen3-coder")}};
  auto r = code::write_claude_agents(root, cfg);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->written == std::vector<std::string>{".claude/agents/karkas-fast-one.md", ".claude/agents/karkas-cheap.md",
                                               ".claude/agents/karkas-strong.md"});
  auto cheap = test::read(root / ".claude/agents/karkas-cheap.md");
  CHECK(cheap.starts_with("---\nname: karkas-cheap\n"));
  CHECK(core::contains(cheap, "\nmodel: claude-haiku-5-5\n---\n"));
  CHECK(core::contains(cheap, "karkas:generated"));
  CHECK(core::contains(cheap, "kk_model_for names karkas-cheap"));
  CHECK_FALSE(fs::exists(root / ".claude/agents/karkas-local.md"));  // Claude Code cannot run it
  // Again: nothing changes. A hand-written file is kept.
  CHECK(code::write_claude_agents(root, cfg)->unchanged.size() == 3);
  test::write(root / ".claude/agents/karkas-strong.md", "---\nname: karkas-strong\nmodel: opus\n---\nmine\n");
  // The cheap tier changes model, Fast_One is gone: rewritten and removed; the user's file stays.
  cfg.models["cheap"].model = "claude-sonnet-5-5";
  cfg.models.erase("Fast_One");
  auto again = code::write_claude_agents(root, cfg);
  REQUIRE(again);
  CHECK(again->written == std::vector<std::string>{".claude/agents/karkas-cheap.md"});
  CHECK(again->skipped == std::vector<std::string>{".claude/agents/karkas-strong.md"});
  CHECK(again->removed == std::vector<std::string>{".claude/agents/karkas-fast-one.md"});
  CHECK(core::contains(test::read(root / ".claude/agents/karkas-cheap.md"), "model: claude-sonnet-5-5"));
  CHECK(test::read(root / ".claude/agents/karkas-strong.md").ends_with("mine\n"));
  CHECK(core::subagent_name("Fast_One") == "karkas-fast-one");
}

TEST_CASE("init: in mode mcp a subagent only serves turns: the two turn tools and a short prompt (token-cost-notes 5)") {
  test::TempDir d;
  const auto& root = d.path();
  core::Config cfg;
  core::ModelTier t;
  t.provider = "anthropic";
  t.model = "claude-haiku-5-5";
  cfg.models["cheap"] = t;
  cfg.agents_mode = "mcp";
  auto r = code::write_claude_agents(root, cfg);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto cheap = test::read(root / ".claude/agents/karkas-cheap.md");
  CHECK(cheap.starts_with("---\nname: karkas-cheap\n"));
  CHECK(core::contains(cheap, "\ntools: mcp__karkas__kk_agent_next, mcp__karkas__kk_agent_act, ToolSearch\n"));
  CHECK(core::contains(cheap, "serve the\n  next run only when it names you (karkas-cheap)"));
  CHECK_FALSE(core::contains(cheap, "A block and a task"));
  CHECK(cheap.size() < 2200);
  // Back to mode api: the subagent works on blocks again, with every tool.
  cfg.agents_mode = "api";
  REQUIRE(code::write_claude_agents(root, cfg)->written.size() == 1);
  auto api = test::read(root / ".claude/agents/karkas-cheap.md");
  CHECK(core::contains(api, "A block and a task"));
  CHECK_FALSE(core::contains(api, "\ntools:"));
}

TEST_CASE("init: the subagents as JSON for claude --agents") {
  core::Config cfg;
  core::ModelTier t;
  t.model = "claude-haiku-5-5";
  cfg.models["cheap"] = t;
  t.provider = "openai_compat";
  t.model = "qwen3-coder";
  cfg.models["local"] = t;
  auto j = code::claude_agents_json(cfg);
  REQUIRE_MESSAGE(j, (j ? "" : j.error().str()));
  auto v = nlohmann::json::parse(*j);
  CHECK(v.size() == 1);
  CHECK(v["karkas-cheap"]["model"] == "claude-haiku-5-5");
  CHECK(v["karkas-cheap"]["description"].get<std::string>().starts_with("Karkas agent on model tier cheap"));
  auto prompt = v["karkas-cheap"]["prompt"].get<std::string>();
  CHECK(prompt.starts_with("You are a Karkas agent"));
  CHECK_FALSE(core::contains(prompt, "karkas:generated"));
  CHECK_FALSE(core::contains(prompt, "---"));
}

TEST_CASE("init: the pins of a block are written next to its code for agents that read files (ADR 0059)") {
  test::FixtureCopy p{"wavkit"};
  auto schema = core::load_schema(p.path());
  REQUIRE(schema);
  core::PinEntry pin;
  pin.text = "keep the delay line a power of two";
  pin.by = "organizer";
  REQUIRE(core::add_pin(*schema, "dsp.echo", pin));
  auto r = code::write_block_guides(*schema);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->written == std::vector<std::string>{"blocks/dsp/echo/AGENTS.md"});
  auto text = test::read(p.path() / "blocks/dsp/echo/AGENTS.md");
  CHECK(core::contains(text, "# Pinned for dsp.echo"));
  CHECK(core::contains(text, "- keep the delay line a power of two (P1 by organizer)"));
  // The user's own text in the file stays; only the section follows the pins.
  test::write(p.path() / "blocks/dsp/echo/AGENTS.md", "My notes.\n\n" + text);
  REQUIRE(core::remove_pin(*schema, "dsp.echo", 1));
  auto r2 = code::write_block_guide(*schema, "dsp.echo");
  REQUIRE(r2);
  CHECK(test::read(p.path() / "blocks/dsp/echo/AGENTS.md") == "My notes.\n\n");
  // A file that held only the section is removed with the last pin.
  REQUIRE(core::add_pin(*schema, "io.reader", pin));
  REQUIRE(code::write_block_guide(*schema, "io.reader"));
  REQUIRE(core::remove_pin(*schema, "io.reader", 1));
  auto r3 = code::write_block_guide(*schema, "io.reader");
  REQUIRE(r3);
  CHECK(r3->removed == std::vector<std::string>{"blocks/io/reader/AGENTS.md"});
  CHECK_FALSE(std::filesystem::exists(p.path() / "blocks/io/reader/AGENTS.md"));
}

TEST_CASE("init: a project in lang auto settles on the languages of the code its blocks hold (ADR 0079)") {
  test::TempDir tmp{"settle_auto"};
  auto root = tmp.path() / "game";
  REQUIRE(code::init_project(root, "a platformer", code::ProjectKind::Auto, "", code::InitOptions{.write_claude = false}));
  test::write(root / "blocks/app/block.ksl", "@block app\npurpose runs the game\nkind entry\nthread main\n");

  // No code yet: nothing to settle, nothing written.
  const auto card = test::read(root / "project.ksl");
  auto none = code::settle_auto_lang(root);
  REQUIRE_MESSAGE(none, (none ? "" : none.error().str()));
  CHECK(none->langs.empty());
  CHECK(test::read(root / "project.ksl") == card);

  // The agents wrote C++: the project becomes a C++ project as karkas init --lang cpp makes it.
  test::write(root / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");
  test::write(root / "blocks/app/impl/game.hpp", "#pragma once\n");
  test::write(root / "blocks/app/tests/unit/app_test.cpp", "#include <doctest/doctest.h>\n");
  test::write(root / "blocks/app/tools/gen.py", "print(1)\n");
  auto s = code::settle_auto_lang(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  CHECK(s->langs == std::vector<std::string>{"cpp", "python"});
  CHECK(s->build_command.empty());
  CHECK(s->test_command.empty());
  const auto text = test::read(root / "project.ksl");
  CHECK(core::contains(text, "idea    a platformer\nlang    cpp python\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n"));
  CHECK(core::contains(text, "rule    blocks talk only through api/ headers\n"));
  CHECK_FALSE(core::contains(text, "auto"));
  auto schema = core::load_schema(root);
  REQUIRE_MESSAGE(schema, (schema ? "" : schema.error().str()));
  CHECK(core::project_has_cpp(schema->project));
  auto cfg = core::load_config(root);
  REQUIRE(cfg);
  CHECK(cfg->lang == "cpp python");
  CHECK(cfg->build_command.empty());

  // Settled once: a project that is no longer in auto is never rewritten.
  auto again = code::settle_auto_lang(root);
  REQUIRE(again);
  CHECK(again->langs.empty());
  CHECK(test::read(root / "project.ksl") == text);
}

TEST_CASE("init: a project in lang auto with Rust or Python code gets the usual commands where none is set (ADR 0079)") {
  test::TempDir tmp{"settle_other"};
  auto rust = tmp.path() / "rusty";
  REQUIRE(code::init_project(rust, "a tool", code::ProjectKind::Auto, "", code::InitOptions{.write_claude = false}));
  test::write(rust / "blocks/app/impl/main.rs", "fn main() {}\n");
  auto r = code::settle_auto_lang(rust);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->langs == std::vector<std::string>{"rust"});
  CHECK(r->build_command == "cargo build");
  CHECK(r->run_command == "cargo run");
  CHECK(r->test_command == "cargo test");
  const auto rust_card = test::read(rust / "project.ksl");
  CHECK(core::contains(rust_card, "lang    rust\n"));
  CHECK(core::contains(rust_card, "rule    blocks talk only through their exported interface\n"));
  CHECK_FALSE(core::contains(rust_card, "cmake-ninja"));
  auto rc = core::load_config(rust);
  REQUIRE(rc);
  CHECK(rc->build_command == "cargo build");
  CHECK(rc->run_command == "cargo run");
  CHECK(rc->test_command == "cargo test");

  // A command the human set stays; only the missing ones are written.
  auto py = tmp.path() / "scripts";
  REQUIRE(code::init_project(py, "a script", code::ProjectKind::Auto, "", code::InitOptions{.write_claude = false}));
  REQUIRE(core::write_config_value(py, "test", "command", std::string("python3 -m unittest")));
  test::write(py / "blocks/app/impl/main.py", "print('hi')\n");
  auto p = code::settle_auto_lang(py);
  REQUIRE_MESSAGE(p, (p ? "" : p.error().str()));
  CHECK(p->langs == std::vector<std::string>{"python"});
  CHECK(p->test_command.empty());
  auto pc = core::load_config(py);
  REQUIRE(pc);
  CHECK(pc->lang == "python");
  CHECK(pc->test_command == "python3 -m unittest");
}

TEST_CASE("init: the usual commands of a language, for the GUI's project page (ADR 0082)") {
  const auto py = code::usual_commands("python");
  CHECK(py.test == "pytest");
  CHECK(py.build.empty());
  CHECK(py.run_hint == "python3 main.py");
  const auto rs = code::usual_commands("rust");
  CHECK(rs.build == "cargo build");
  CHECK(rs.run == "cargo run");
  CHECK(rs.test == "cargo test");
  CHECK(code::usual_commands("ts").test == "node --test");  // an alias is the language
  CHECK(code::usual_commands("go").test == "go test ./...");
  const auto cpp = code::usual_commands("cpp");  // Karkas generates the build of C++
  CHECK(cpp.build.empty());
  CHECK(cpp.run.empty());
  CHECK(cpp.test.empty());
  CHECK(code::usual_commands("auto").test.empty());
}
