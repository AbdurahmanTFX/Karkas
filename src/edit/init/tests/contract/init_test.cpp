#include <doctest/doctest.h>

#include <algorithm>
#include <nlohmann/json.hpp>

#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/roles.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;

TEST_CASE("init: project ids from folder names") {
  CHECK(edit::project_id_from("Flappy-Birds") == "flappy_birds");
  CHECK(edit::project_id_from("wavkit") == "wavkit");
  CHECK(edit::project_id_from("2048") == "");
  CHECK(edit::project_id_from("") == "");
}

TEST_CASE("init: a new folder gets the project frame (lang auto by default, --lang cpp for C++, provider-neutral)") {
  test::TempDir tmp;
  auto root = tmp.path() / "My Game";
  auto r = edit::init_project(root, "a tiny arcade game", edit::ProjectKind::Auto, "cpp", edit::InitOptions{.write_claude = false});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->name == "my_game");
  CHECK_FALSE(r->existing_code);
  CHECK(r->written == std::vector<std::string>{"project.ksl", "karkas.toml", "cmake/user.cmake", ".gitignore", "AGENTS.md"});
  const auto ignored = test::read(root / ".gitignore");
  for (const char* made : {"/build/", "__pycache__/", "node_modules/", ".venv/", ".pytest_cache/"}) CHECK_MESSAGE(base::contains(ignored, std::string(made) + "\n"), made);
  CHECK(base::contains(test::read(root / "AGENTS.md"), "kk_propose_change"));
  // Without Claude Code, CLAUDE.md and .claude/agents/ are not created, and karkas.toml has no hardcoded Claude tiers.
  CHECK_FALSE(fs::exists(root / "CLAUDE.md"));
  CHECK_FALSE(fs::exists(root / ".claude"));
  auto toml_text = test::read(root / "karkas.toml");
  CHECK_FALSE(base::contains(toml_text, "\n[models.strong]"));
  CHECK(base::contains(toml_text, "# --- Models"));
  CHECK(fs::is_directory(root / "blocks"));
  CHECK(fs::is_directory(root / ".karkas"));
  auto s = project::load_schema(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  CHECK(s->project.name == "my_game");
  CHECK(s->project.idea.value == "a tiny arcade game");
  CHECK(s->project.lang.value == "cpp");
  CHECK(project::load_config(root));
  // A second init in the same folder is refused.
  CHECK_FALSE(edit::init_project(root));

  // When Claude Code is explicitly requested, both AGENTS.md and CLAUDE.md are written.
  auto cl_root = tmp.path() / "claude_proj";
  auto clr = edit::init_project(cl_root, "demo", edit::ProjectKind::Auto, "cpp", edit::InitOptions{.write_claude = true});
  REQUIRE_MESSAGE(clr, (clr ? "" : clr.error().str()));
  CHECK(fs::exists(cl_root / "AGENTS.md"));
  CHECK(fs::exists(cl_root / "CLAUDE.md"));
  CHECK(base::contains(test::read(cl_root / "CLAUDE.md"), "kk_propose_change"));

  // Empty folder without --lang defaults to `lang auto` with no C++ boilerplate (MLANG-02).
  auto auto_root = tmp.path() / "web_site";
  auto ar = edit::init_project(auto_root, "math portal");
  REQUIRE_MESSAGE(ar, (ar ? "" : ar.error().str()));
  CHECK(base::contains(test::read(auto_root / "project.ksl"), "lang    auto\n"));
  CHECK_FALSE(base::contains(test::read(auto_root / "project.ksl"), "cmake-ninja"));
  CHECK_FALSE(fs::exists(auto_root / "cmake" / "user.cmake"));
  CHECK(base::contains(test::read(auto_root / "karkas.toml"), "lang = \"auto\""));
  CHECK(project::load_config(auto_root));

  // Explicit --lang "javascript html css" sets JS test template and skips C++ rules (MLANG-01).
  auto js_root = tmp.path() / "portal";
  auto jr = edit::init_project(js_root, "math portal", edit::ProjectKind::Auto, "javascript html css");
  REQUIRE_MESSAGE(jr, (jr ? "" : jr.error().str()));
  CHECK(base::contains(test::read(js_root / "project.ksl"), "lang    javascript html css\n"));
  CHECK_FALSE(base::contains(test::read(js_root / "project.ksl"), "Result<T>"));
  CHECK_FALSE(fs::exists(js_root / "cmake" / "user.cmake"));
  CHECK(base::contains(test::read(js_root / "karkas.toml"), "command = \"node --test\""));
  CHECK(project::load_config(js_root));
}

TEST_CASE("init: a folder with code keeps its standard and gets no rules") {
  test::TempDir tmp;
  auto root = tmp.path() / "game";
  fs::create_directories(root / "src");
  test::write(root / "src/main.cpp", "int main() { return 0; }\n");
  test::write(root / "CMakeLists.txt", "set(CMAKE_CXX_STANDARD 17)\n");
  auto r = edit::init_project(root);
  REQUIRE(r);
  CHECK(r->existing_code);
  auto text = test::read(root / "project.ksl");
  CHECK(base::contains(text, "std     c++17"));
  CHECK_FALSE(base::contains(text, "rule"));
  CHECK(test::read(root / "src/main.cpp") == "int main() { return 0; }\n");
}

TEST_CASE("init: the agent guide is a managed block of AGENTS.md (and CLAUDE.md when requested)") {
  test::TempDir tmp;
  auto root = tmp.path();
  test::write(root / "AGENTS.md", "# My notes\nbuild with make\n");
  auto a = edit::write_agent_guide(root);
  REQUIRE(a);
  CHECK(*a == "updated");
  auto text = test::read(root / "AGENTS.md");
  CHECK(text.starts_with("# My notes\nbuild with make\n\n<!-- karkas:begin"));
  CHECK(base::contains(text, "Schema first"));
  CHECK(text.ends_with("<!-- karkas:end -->\n"));
  // Again: nothing changes; an edited block is replaced, the user's text stays.
  CHECK(*edit::write_agent_guide(root) == "unchanged");
  auto edited = base::replace_all(text, "Schema first", "old text");
  test::write(root / "AGENTS.md", edited + "## After\nmore notes\n");
  CHECK(*edit::write_agent_guide(root) == "updated");
  auto again = test::read(root / "AGENTS.md");
  CHECK(again == text + "## After\nmore notes\n");
  // Explicit CLAUDE.md target works identically.
  auto ca = edit::write_agent_guide(root, "CLAUDE.md");
  REQUIRE(ca);
  CHECK(*ca == "created");
  CHECK(base::contains(test::read(root / "CLAUDE.md"), "Schema first"));
}

TEST_CASE("init: Claude Code subagents follow the model tiers (ADR 0013)") {
  test::TempDir tmp;
  auto root = tmp.path();
  project::Config cfg;
  auto tier = [](std::string provider, std::string model) {
    project::ModelTier t;
    t.provider = std::move(provider);
    t.model = std::move(model);
    return t;
  };
  cfg.models = {{"strong", tier("anthropic", "claude-opus-5-5")},
                {"cheap", tier("anthropic", "claude-haiku-5-5")},
                {"Fast_One", tier("anthropic", "claude-sonnet-5-5")},
                {"local", tier("openai_compat", "qwen3-coder")}};
  auto r = edit::write_claude_agents(root, cfg);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->written == std::vector<std::string>{".claude/agents/karkas-fast-one.md", ".claude/agents/karkas-cheap.md",
                                               ".claude/agents/karkas-strong.md"});
  auto cheap = test::read(root / ".claude/agents/karkas-cheap.md");
  CHECK(cheap.starts_with("---\nname: karkas-cheap\n"));
  CHECK(base::contains(cheap, "\nmodel: claude-haiku-5-5\n---\n"));
  CHECK(base::contains(cheap, "karkas:generated"));
  CHECK(base::contains(cheap, "kk_model_for names karkas-cheap"));
  CHECK_FALSE(fs::exists(root / ".claude/agents/karkas-local.md"));  // Claude Code cannot run it
  // Again: nothing changes. A hand-written file is kept.
  CHECK(edit::write_claude_agents(root, cfg)->unchanged.size() == 3);
  test::write(root / ".claude/agents/karkas-strong.md", "---\nname: karkas-strong\nmodel: opus\n---\nmine\n");
  // The cheap tier changes model, Fast_One is gone: rewritten and removed; the user's file stays.
  cfg.models["cheap"].model = "claude-sonnet-5-5";
  cfg.models.erase("Fast_One");
  auto again = edit::write_claude_agents(root, cfg);
  REQUIRE(again);
  CHECK(again->written == std::vector<std::string>{".claude/agents/karkas-cheap.md"});
  CHECK(again->skipped == std::vector<std::string>{".claude/agents/karkas-strong.md"});
  CHECK(again->removed == std::vector<std::string>{".claude/agents/karkas-fast-one.md"});
  CHECK(base::contains(test::read(root / ".claude/agents/karkas-cheap.md"), "model: claude-sonnet-5-5"));
  cfg.models["cheap"].effort = "low";  // Claude Code reads it there (ADR 0109)
  REQUIRE(edit::write_claude_agents(root, cfg));
  CHECK(base::contains(test::read(root / ".claude/agents/karkas-cheap.md"), "\nmodel: claude-sonnet-5-5\neffort: low\n---\n"));
  CHECK(test::read(root / ".claude/agents/karkas-strong.md").ends_with("mine\n"));
  CHECK(project::subagent_name("Fast_One") == "karkas-fast-one");
}

TEST_CASE("init: in mode mcp a subagent only serves turns: the two turn tools and a short prompt (token-cost-notes 5)") {
  test::TempDir d;
  const auto& root = d.path();
  project::Config cfg;
  project::ModelTier t;
  t.provider = "anthropic";
  t.model = "claude-haiku-5-5";
  cfg.models["cheap"] = t;
  cfg.agents_mode = "mcp";
  auto r = edit::write_claude_agents(root, cfg);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto cheap = test::read(root / ".claude/agents/karkas-cheap.md");
  CHECK(cheap.starts_with("---\nname: karkas-cheap\n"));
  CHECK(base::contains(cheap, "\ntools: mcp__karkas__kk_agent_next, mcp__karkas__kk_agent_act, ToolSearch\n"));
  CHECK(base::contains(cheap, "serve the\n  next run only when it names you (karkas-cheap)"));
  CHECK_FALSE(base::contains(cheap, "A block and a task"));
  CHECK(cheap.size() < 2200);
  // Back to mode api: the subagent works on blocks again, with every tool.
  cfg.agents_mode = "api";
  REQUIRE(edit::write_claude_agents(root, cfg)->written.size() == 1);
  auto api = test::read(root / ".claude/agents/karkas-cheap.md");
  CHECK(base::contains(api, "A block and a task"));
  CHECK_FALSE(base::contains(api, "\ntools:"));
}

TEST_CASE("init: in mode tool the subagents of Claude Code are the roles") {
  test::TempDir d;
  const auto& root = d.path();
  project::Config cfg;
  project::ModelTier t;
  t.provider = "anthropic";
  t.model = "claude-haiku-5-5";
  cfg.models["cheap"] = t;
  REQUIRE(edit::write_claude_agents(root, cfg));  // the tier of the time before
  const auto file = [&](const std::string& role) { return root / ".claude/agents" / ("karkas-" + role + ".md"); };
  CHECK(fs::exists(file("cheap")));
  cfg.agents_mode = "tool";
  test::write(root / ".karkas/roles/money.md", "---\nfor: checks \"sums\": cents \\ euro {{text}} {{{role}}}\x7F\nbase: tester\n---\nWhole {{role}} cents.\n");
  test::write(file("designer"), "---\nname: karkas-designer\n---\nmine\n");
  const auto r = edit::write_claude_agents(root, cfg);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->written.size() == 6);
  CHECK(r->skipped == std::vector<std::string>{".claude/agents/karkas-designer.md"});
  CHECK(r->removed == std::vector<std::string>{".claude/agents/karkas-cheap.md"});
  const auto tester = test::read(file("tester"));
  INFO(tester);
  CHECK(tester.starts_with("---\nname: karkas-tester\ndescription: \"Writes the tests"));
  CHECK(base::contains(tester, "karkas:generated"));
  CHECK(base::contains(tester, project::role_text(*project::role_named(root, "tester"))));
  CHECK(base::contains(tester, "kk_brief(role=\"tester\", "));
  for (const char* role : {"architect", "worker", "tester", "checker", "finder", "money"}) {
    const auto text = test::read(file(role));
    CAPTURE(role);
    const auto head = text.substr(0, text.find("\n---\n"));
    CHECK_FALSE(base::contains(head, "\nmodel:"));  // the chat decides
    const bool only_reads = std::string_view(role) == "architect" || std::string_view(role) == "finder";
    CHECK(base::contains(head, "\ndisallowedTools: Edit, Write, NotebookEdit") == only_reads);
    CHECK_FALSE(base::contains(head, "{{"));
  }
  // Words of a person: quotes, a colon and a backslash keep the head whole, braces stay as they are.
  const auto money = test::read(file("money"));
  const auto said = money.substr(money.find("description: ") + 13);
  CHECK(nlohmann::json::parse(said.substr(0, said.find('\n'))).get<std::string>().starts_with("Checks \"sums\": cents \\ euro {{text}} {{{role}}} ."));
  CHECK_FALSE(base::contains(money.substr(0, money.find("\n---\n")), "\x7F"));
  CHECK(base::contains(money, "Whole {{role}} cents."));
  CHECK(base::contains(money, "from .karkas/roles/money.md"));
  // Again nothing changes, a role that is gone takes its file along, the person's file stays.
  CHECK(edit::write_claude_agents(root, cfg)->unchanged.size() == 6);
  fs::remove(root / ".karkas/roles/money.md");
  CHECK(edit::write_claude_agents(root, cfg)->removed == std::vector<std::string>{".claude/agents/karkas-money.md"});
  cfg.agents_mode = "mcp";
  CHECK(edit::write_claude_agents(root, cfg)->removed.size() == 5);
  CHECK(fs::exists(file("cheap")));
  CHECK(test::read(file("designer")).ends_with("mine\n"));
}

TEST_CASE("init: a role added later has its file, only where Karkas wrote some before") {
  test::TempDir d;
  const auto& root = d.path();
  project::Config cfg;
  cfg.agents_mode = "tool";
  CHECK(edit::renew_claude_agents(root, cfg)->written.empty());
  test::write(root / ".claude/agents/mine.md", "mine\n");
  test::write(root / ".claude/agents/karkas-tester.md", "mine\n");
  CHECK(edit::renew_claude_agents(root, cfg)->written.empty());
  CHECK_FALSE(fs::exists(root / ".claude/agents/karkas-worker.md"));
  REQUIRE(edit::write_claude_agents(root, cfg));
  test::write(root / ".karkas/roles/money.md", "Whole cents.\n");
  CHECK(edit::renew_claude_agents(root, cfg)->written == std::vector<std::string>{".claude/agents/karkas-money.md"});
}

TEST_CASE("init: what a person made of a file for Claude Code stays (ADR 0126)") {
  test::TempDir d;
  const auto& root = d.path();
  project::Config cfg;
  cfg.agents_mode = "tool";
  const auto file = [&](const std::string& name) { return root / ".claude/agents" / (name + ".md"); };
  const auto rel = [](const std::string& name) { return ".claude/agents/" + name + ".md"; };
  test::write(root / ".karkas/roles/money.md", "---\nfor: counts\nbase: tester\n---\nWhole cents.\n");
  REQUIRE(edit::write_claude_agents(root, cfg));
  const auto worker = test::read(file("karkas-worker"));
  test::write(file("karkas-checker"), test::read(file("karkas-checker")) + "Our own rule.\n");
  test::write(file("karkas-gpu"), base::replace_all(worker, "karkas-worker", "karkas-gpu") + "Only shaders.\n");
  test::write(file("karkas-copy"), worker);
  test::write(file("karkas-money"), test::read(file("karkas-money")) + "Mine.\n");
  test::write(file("karkas-finder"), base::replace_all(test::read(file("karkas-finder")), "\n", "\r\n"));  // as git writes it on Windows
  auto r = edit::renew_claude_agents(root, cfg);
  REQUIRE(r);
  CHECK(r->written.empty());
  CHECK(r->removed.empty());
  CHECK(r->skipped == std::vector<std::string>{rel("karkas-checker"), rel("karkas-money")});
  CHECK(r->unchanged.size() == 5);
  // Its role is gone, or changes: what a person changed stays all the same, what nobody did follows.
  fs::remove(root / ".karkas/roles/money.md");
  test::write(root / ".karkas/roles/finder.md", "---\nbase: finder\n---\nLook at the log first.\n");
  r = edit::renew_claude_agents(root, cfg);
  REQUIRE(r);
  CHECK(r->written == std::vector<std::string>{rel("karkas-finder")});
  CHECK(r->removed.empty());
  CHECK(test::read(file("karkas-checker")).ends_with("Our own rule.\n"));
  CHECK(test::read(file("karkas-gpu")).ends_with("Only shaders.\n"));
  CHECK(test::read(file("karkas-money")).ends_with("Mine.\n"));
  CHECK(test::read(file("karkas-copy")) == worker);
  // A file Karkas wrote before it marked them that way is still its own.
  const auto mark = worker.find(" stamp=");
  REQUIRE(mark != std::string::npos);
  auto before = worker;
  before.erase(mark, 23);
  CHECK(base::contains(before, "yours and stays. -->"));
  test::write(file("karkas-worker"), before);
  CHECK(edit::renew_claude_agents(root, cfg)->written == std::vector<std::string>{rel("karkas-worker")});
  CHECK(test::read(file("karkas-worker")) == worker);
}

TEST_CASE("init: a role whose file cannot be read keeps its last subagent, and says why") {
  test::TempDir d;
  const auto& root = d.path();
  project::Config cfg;
  cfg.agents_mode = "tool";
  test::write(root / ".karkas/roles/tester.md", "---\nbase: tester\n---\nWhole cents.\n");
  REQUIRE(edit::write_claude_agents(root, cfg)->problems.empty());
  test::write(root / ".karkas/roles/tester.md", "---\nbase: tester\nmodel: opus\n---\nWhole cents.\n");
  const auto r = edit::write_claude_agents(root, cfg);
  REQUIRE(r);
  CHECK(r->written.empty());
  CHECK(r->removed.empty());
  CHECK(r->problems == std::vector<std::string>{".karkas/roles/tester.md: a head has for, base and edits, not model"});
  CHECK(base::contains(test::read(root / ".claude/agents/karkas-tester.md"), "\nWhole cents.\n"));
}

TEST_CASE("init: the subagents as JSON for claude --agents") {
  project::Config cfg;
  project::ModelTier t;
  t.model = "claude-haiku-5-5";
  cfg.models["cheap"] = t;
  t.provider = "openai_compat";
  t.model = "qwen3-coder";
  cfg.models["local"] = t;
  auto j = edit::claude_agents_json(cfg);
  REQUIRE_MESSAGE(j, (j ? "" : j.error().str()));
  auto v = nlohmann::json::parse(*j);
  CHECK(v.size() == 1);
  CHECK(v["karkas-cheap"]["model"] == "claude-haiku-5-5");
  CHECK(v["karkas-cheap"]["description"].get<std::string>().starts_with("Karkas agent on model tier cheap"));
  auto prompt = v["karkas-cheap"]["prompt"].get<std::string>();
  CHECK(prompt.starts_with("You are a Karkas agent"));
  CHECK_FALSE(base::contains(prompt, "karkas:generated"));
  CHECK_FALSE(base::contains(prompt, "---"));
}

TEST_CASE("init: the pins of a block are written next to its code for agents that read files (ADR 0059)") {
  test::FixtureCopy p{"wavkit"};
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  project::PinEntry pin;
  pin.text = "keep the delay line a power of two";
  pin.by = "organizer";
  REQUIRE(project::add_pin(*schema, "dsp.echo", pin));
  auto r = edit::write_block_guides(*schema);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->written == std::vector<std::string>{"blocks/dsp/echo/AGENTS.md"});
  auto text = test::read(p.path() / "blocks/dsp/echo/AGENTS.md");
  CHECK(base::contains(text, "# Pinned for dsp.echo"));
  CHECK(base::contains(text, "- keep the delay line a power of two (P1 by organizer)"));
  // The user's own text in the file stays; only the section follows the pins.
  test::write(p.path() / "blocks/dsp/echo/AGENTS.md", "My notes.\n\n" + text);
  REQUIRE(project::remove_pin(*schema, "dsp.echo", 1));
  auto r2 = edit::write_block_guide(*schema, "dsp.echo");
  REQUIRE(r2);
  CHECK(test::read(p.path() / "blocks/dsp/echo/AGENTS.md") == "My notes.\n\n");
  // A file that held only the section is removed with the last pin.
  REQUIRE(project::add_pin(*schema, "io.reader", pin));
  REQUIRE(edit::write_block_guide(*schema, "io.reader"));
  REQUIRE(project::remove_pin(*schema, "io.reader", 1));
  auto r3 = edit::write_block_guide(*schema, "io.reader");
  REQUIRE(r3);
  CHECK(r3->removed == std::vector<std::string>{"blocks/io/reader/AGENTS.md"});
  CHECK_FALSE(std::filesystem::exists(p.path() / "blocks/io/reader/AGENTS.md"));
}

TEST_CASE("init: a project in lang auto settles on the languages of the code its blocks hold (ADR 0079)") {
  test::TempDir tmp{"settle_auto"};
  auto root = tmp.path() / "game";
  REQUIRE(edit::init_project(root, "a platformer", edit::ProjectKind::Auto, "", edit::InitOptions{.write_claude = false}));
  test::write(root / "blocks/app/block.ksl", "@block app\npurpose runs the game\nkind entry\nthread main\n");

  // No code yet: nothing to settle, nothing written.
  const auto card = test::read(root / "project.ksl");
  auto none = edit::settle_auto_lang(root);
  REQUIRE_MESSAGE(none, (none ? "" : none.error().str()));
  CHECK(none->langs.empty());
  CHECK(test::read(root / "project.ksl") == card);

  // The agents wrote C++: the project becomes a C++ project as karkas init --lang cpp makes it.
  test::write(root / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");
  test::write(root / "blocks/app/impl/game.hpp", "#pragma once\n");
  test::write(root / "blocks/app/tests/unit/app_test.cpp", "#include <doctest/doctest.h>\n");
  test::write(root / "blocks/app/tools/gen.py", "print(1)\n");
  auto s = edit::settle_auto_lang(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  CHECK(s->langs == std::vector<std::string>{"cpp", "python"});
  CHECK(s->build_command.empty());
  CHECK(s->test_command.empty());
  const auto text = test::read(root / "project.ksl");
  CHECK(base::contains(text, "idea    a platformer\nlang    cpp python\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n"));
  CHECK(base::contains(text, "rule    blocks talk only through api/ headers\n"));
  CHECK_FALSE(base::contains(text, "auto"));
  auto schema = project::load_schema(root);
  REQUIRE_MESSAGE(schema, (schema ? "" : schema.error().str()));
  CHECK(project::project_has_cpp(schema->project));
  auto cfg = project::load_config(root);
  REQUIRE(cfg);
  CHECK(cfg->lang == "cpp python");
  CHECK(cfg->build_command.empty());

  // Settled once: a project that is no longer in auto is never rewritten.
  auto again = edit::settle_auto_lang(root);
  REQUIRE(again);
  CHECK(again->langs.empty());
  CHECK(test::read(root / "project.ksl") == text);
}

TEST_CASE("init: a project in lang auto with Rust or Python code gets the usual commands where none is set (ADR 0079)") {
  test::TempDir tmp{"settle_other"};
  auto rust = tmp.path() / "rusty";
  REQUIRE(edit::init_project(rust, "a tool", edit::ProjectKind::Auto, "", edit::InitOptions{.write_claude = false}));
  test::write(rust / "blocks/app/impl/main.rs", "fn main() {}\n");
  auto r = edit::settle_auto_lang(rust);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->langs == std::vector<std::string>{"rust"});
  CHECK(r->build_command == "cargo build");
  CHECK(r->run_command == "cargo run");
  CHECK(r->test_command == "cargo test");
  const auto rust_card = test::read(rust / "project.ksl");
  CHECK(base::contains(rust_card, "lang    rust\n"));
  CHECK(base::contains(rust_card, "rule    blocks talk only through their exported interface\n"));
  CHECK_FALSE(base::contains(rust_card, "cmake-ninja"));
  auto rc = project::load_config(rust);
  REQUIRE(rc);
  CHECK(rc->build_command == "cargo build");
  CHECK(rc->run_command == "cargo run");
  CHECK(rc->test_command == "cargo test");

  // A command the human set stays; only the missing ones are written.
  auto py = tmp.path() / "scripts";
  REQUIRE(edit::init_project(py, "a script", edit::ProjectKind::Auto, "", edit::InitOptions{.write_claude = false}));
  REQUIRE(project::write_config_value(py, "test", "command", std::string("python3 -m unittest")));
  test::write(py / "blocks/app/impl/main.py", "print('hi')\n");
  auto p = edit::settle_auto_lang(py);
  REQUIRE_MESSAGE(p, (p ? "" : p.error().str()));
  CHECK(p->langs == std::vector<std::string>{"python"});
  CHECK(p->test_command.empty());
  auto pc = project::load_config(py);
  REQUIRE(pc);
  CHECK(pc->lang == "python");
  CHECK(pc->test_command == "python3 -m unittest");
}

TEST_CASE("init: the usual commands of a language, for the GUI's project page (ADR 0082)") {
  const auto py = edit::usual_commands("python");
  CHECK(py.test == "pytest");
  CHECK(py.build.empty());
  CHECK(py.run_hint == "python3 main.py");
  const auto rs = edit::usual_commands("rust");
  CHECK(rs.build == "cargo build");
  CHECK(rs.run == "cargo run");
  CHECK(rs.test == "cargo test");
  CHECK(edit::usual_commands("ts").test == "node --test");  // an alias is the language
  CHECK(edit::usual_commands("go").test == "go test ./...");
  const auto cpp = edit::usual_commands("cpp");  // Karkas generates the build of C++
  CHECK(cpp.build.empty());
  CHECK(cpp.run.empty());
  CHECK(cpp.test.empty());
  CHECK(edit::usual_commands("auto").test.empty());
}

TEST_CASE("init: the guide and the subagents name the folders of a block as the project calls them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  REQUIRE(edit::write_agent_guide(p.path(), "GUIDE.md"));
  const auto guide = test::read(p / "GUIDE.md");
  CHECK_MESSAGE(base::contains(guide, "`src/<id>/`"), guide);
  project::Config cfg;
  cfg.models["cheap"].provider = "anthropic";
  cfg.models["cheap"].model = "claude-haiku-5-5";
  const auto agents = edit::write_claude_agents(p.path(), cfg);
  REQUIRE_MESSAGE(agents, (agents ? "" : agents.error().str()));
  const auto agent = test::read(p / ".claude/agents/karkas-cheap.md");
  CHECK_MESSAGE(base::contains(agent, "include/, code/ and checks/contract/"), agent);
  const auto usual = test::usual_folders(guide + agent);
  CHECK_MESSAGE(usual.empty(), usual);
}

TEST_CASE("init: in a new project the AI of the user does the work, one with settings keeps them (ADR 0123)") {
  test::TempDir tmp;
  for (const std::string lang : {"cpp", "python", "auto"}) {
    REQUIRE(edit::init_project(tmp / lang, "demo", edit::ProjectKind::Auto, lang, edit::InitOptions{.write_claude = false}));
    const auto fresh = project::load_config(tmp / lang);
    REQUIRE_MESSAGE(fresh, (fresh ? "" : fresh.error().str()));
    CHECK_MESSAGE(fresh->tool(), lang);
    CHECK_MESSAGE(fresh->auto_approve, lang);
  }
  test::write(tmp / "old/karkas.toml", "[project]\nlang = \"cpp\"\n");
  REQUIRE(edit::init_project(tmp / "old", "demo", edit::ProjectKind::Auto, "cpp", edit::InitOptions{.write_claude = false}));
  const test::OwnAgents on;  // what the file says; while the agents are off all are read as "tool" (docs/adr/0128)
  const auto old = project::load_config(tmp / "old");
  REQUIRE(old);
  CHECK(old->agents_mode == "api");
  CHECK_FALSE(old->auto_approve);
  REQUIRE(edit::init_project(tmp / "notes", "demo", edit::ProjectKind::Notes, "", edit::InitOptions{.write_claude = false}));
  CHECK(project::load_config(tmp / "notes")->agents_mode == "api");
}
