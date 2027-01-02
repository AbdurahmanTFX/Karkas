#pragma once
// karkas.toml (appendix E). Search order: <project>/karkas.toml, then
// ~/.config/karkas/config.toml; values from the project file take precedence.
// API keys are never stored in files: only environment variable names (ADR 0011, ADR 0055).
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::project {

struct ModelTier {
  std::string provider = "anthropic";  // anthropic | openai_compat | mcp | karkas_ai (docs/adr/0062)
  std::string model;
  std::string base_url;  // openai_compat; anthropic default https://api.anthropic.com
  std::string effort;    // output_config.effort ("" = model default)
  std::string fallbacks = "auto";  // "default" | "off" | "auto" (on where the model supports it)
  // Environment variable holding this API's key ("" = ANTHROPIC_API_KEY or OPENAI_API_KEY by
  // provider; unused for provider = "mcp"). Only the variable's name is stored, never the key (ADR 0011).
  std::string api_key_env;
  // For provider = "mcp": optional target MCP client id ("agy", "cursor", "claude", "any"...).
  // model of an MCP tier is optional: the model that client should run (headless launch passes it).
  std::string mcp_client;
  // The AI this one is, with another model (docs/adr/0109): a place that says "claude:sonnet" means the AI `claude` running sonnet. "" = it
  // has a section of its own in the file.
  std::string of;
  // Why api_key_env of the file was not taken ("" = it was fine): not a variable name, or the API key itself
  // pasted there. The value is dropped on load and never shown; runs of this tier fail with this text (ADR 0057).
  std::string key_env_error;
  // How an agent that has one tool gives its answer: "tools" calls it; "schema": the text of the answer is the input of the
  // tool and the server holds it to its schema. For a small model of one's own, openai_compat only (ADR 0097).
  std::string answers = "tools";
  [[nodiscard]] bool is_mcp() const { return provider == "mcp"; }
  [[nodiscard]] bool by_schema() const { return answers == "schema" && provider == "openai_compat"; }
  // The MCP client this tier's turns are meant for: client of a provider = "mcp" tier other than
  // "", "any" or "generic". Only that client's `karkas mcp` takes them (ADR 0056); "" = any client.
  [[nodiscard]] std::string bound_client() const;
  [[nodiscard]] std::string key_env() const;
  // Model id an external Claude Code session can run for this tier: the model of an Anthropic
  // tier, "" otherwise (ADR 0013).
  [[nodiscard]] std::string claude_model() const;
};

// The name of an environment variable as api_key_env holds it (ADR 0011, ADR 0057): A-Z, 0-9 and _, not a
// digit first, at most 64 characters, and nothing that looks like a key ("DEEPSEEK_API_KEY").
bool is_env_var_name(std::string_view s);
// A value that looks like an API key itself rather than a variable name ("sk-...", "AIza...", a long string of
// letters and digits): it must never be stored, shown or logged.
bool looks_like_secret(std::string_view s);
// Why `s` cannot be an api_key_env ("" = it can); never contains `s`.
std::string key_env_problem(std::string_view s);

// Name of the generated Claude Code subagent of a tier (.claude/agents/<name>.md):
// "karkas-<tier>" in lowercase letters, digits and hyphens (ADR 0013).
std::string subagent_name(std::string_view tier);
// The name of an AI of the project with another model, as a place holds it: "claude:sonnet"; `model` "" = as it is.
std::string with_model(std::string_view tier, std::string_view model);

// A model pinned for a part of the block tree (ADR 0011).
struct Pin {
  std::string tier;  // "" = nothing pinned: [roles] and routing decide
  std::string by;    // "block game", "level 2" (for the journal and the GUI)
};

struct Price {
  double input = 0.0;   // USD per 1M tokens
  double output = 0.0;  // USD per 1M tokens
  // Optional absolute overrides (USD per 1M tokens) when a model's cache prices are
  // not the standard multiples of the input price (e.g. cache reads at 0.05x).
  double cache_read = -1.0;
  double cache_write_5m = -1.0;
  double cache_write_1h = -1.0;
};

// The model maps of one mode of the agents (ADR 0024): which tier works where.
struct ModelMaps {
  // [roles]: role → tier or "auto"
  std::map<std::string, std::string> roles = {{"architect", "strong"},
                                              {"orchestrator", "strong"},
                                              {"navigator", "medium"},
                                              {"worker", "auto"},
                                              {"tester", "cheap"},
                                              {"designer", "medium"}};
  std::map<int, std::string> levels;               // [levels]
  std::map<std::string, std::string> block_tiers;  // [blocks]
  std::vector<std::string> escalate;               // [routing] escalate
  std::string task;                                // [routing] task: the AI of every agent for now, before all of these; "" = none
};

// [spec] (docs/adr/0095): the formulas of the parts of the blocks and the models that write and use them.
struct SpecConfig {
  int critic_rounds = 0;        // a second model looks at a new formula and the first one answers it, so many times (0 to 2)
  double budget_usd = 0;        // what one run over many parts may cost, 0 = no limit; it stops and says what is left
  long long budget_tokens = 0;  // the same in tokens, a read from the cache counts a tenth
  int slice_tokens = 40000;     // what a model gets to read of one part: its code and what the parts around it say
  bool worker_says = true;      // a worker that changed code under a guarantee says in its report whether it still holds
  bool find = true;             // a ticket starts with the search by guarantees...
  double find_from = 0.5;       // ...once this share of the parts has a formula
  double min_score = 0.5;       // a search with no better row looks at the words of the parts without a formula too
  int fog = 3;                  // so many of those get their formula on the way
  bool localize = false;        // for a bug a model reads the parts the search puts first and names the lines
};

// [evidence] (docs/adr/0095): what the tests show. Empty commands: a CMake project, built with --coverage aside and read by gcov.
struct EvidenceConfig {
  std::string build_command;     // makes the build that measures
  std::string list_command;      // the names of the tests, one a line
  std::string coverage_command;  // runs the test {test} and leaves what it covered in the file {out}, as lcov
  int home_lines = 3;            // a block with fewer covered lines does not say where a test belongs
  int mutants = 20;              // of one guarantee
};

// [shop] (docs/adr/0096): nodes of our own beside those of the program.
struct ShopConfig {
  std::vector<std::string> folders;  // each holds nodes, one a folder; relative to the project
  // Where `karkas shop update` reads the library from (docs/adr/0105); "" = never. What it gives is signed, whoever runs the address.
  std::string library = "https://karkas-library.abdurahmanilahunov.workers.dev";
};

struct Config {
  // [project]
  std::string lang = "cpp";
  std::string build = "cmake-ninja";
  std::string build_dir = "build";
  // Extra arguments of the CMake configure step, space-separated ("-DBUILD_TESTS=ON").
  std::string cmake_args;
  // [project] build_command: how a project with its own build is built, from the project root
  // ("cmake --build --preset linux-release"); Karkas then configures nothing. "" = Karkas's own
  // configure + build in build_dir (ADR 0027).
  std::string build_command;
  // [project] verify_command: the quicker build that checks the agents' work ("cmake --build --preset
  // linux-debug": no LTO, no optimizer); the release build_command is then left to the human or CI.
  // "" = build_command (ADR 0029; Endless Sky: a release build with LTO 4-6 min).
  std::string verify_command;
  // [project] compile_commands: the compile_commands.json of that build, relative to the project root,
  // for the quick compile check of a worker's files; "" = looked for in the root and the build folder.
  std::string compile_commands;
  // [project] run_command: how "build and run" starts the project's program, run by `sh -c` from the
  // project root after the build ("build/bin/game --windowed"). "" = the program of the entry block
  // that Karkas's generated CMake builds (<build_dir>/<project name>); a project with its own build
  // names its program here (ADR 0037).
  std::string run_command;
  // [test] command: how a project with its own build (CMakeLists.txt not generated by Karkas)
  // runs its tests, from the project root after the build ("build/test/blobbytest").
  // "" = ctest in the build folder (ADR 0016).
  std::string test_command;
  // [test] block_command: the tests of one block alone, what an agent runs while it works on it (docs/adr/0100): {block} its id, {dir} its
  // folder, {files} its test files ("npx vitest run {dir}"). "" = Karkas finds the way itself for pytest, unittest, node --test, go test
  // and the labels of ctest, and runs all tests elsewhere.
  std::string test_block_command;
  // [test] dir and guide (an imported project, ADR 0029): where a tester writes a test of a finished
  // feature in the project's own framework, and the file that says how such a test is written. With both
  // and a test command, a feature ticket ends with that behaviour test, not only with a build. The test
  // command gets the test files of the ticket in KK_TEST_FILES (space-separated, from the project root).
  std::string test_dir;
  std::string test_guide;
  // [models.*]
  std::map<std::string, ModelTier> models;  // strong | medium | cheap | local
  // [roles]: role → tier or "auto"
  std::map<std::string, std::string> roles = {{"architect", "strong"},
                                              {"orchestrator", "strong"},
                                              {"navigator", "medium"},
                                              {"worker", "auto"},
                                              {"tester", "cheap"},
                                              {"designer", "medium"}};
  // [levels]: tier per level of the block tree (0 = the project: orchestrator, architect of
  // the top level; 1 = top-level blocks; 2 = their children; ...).
  std::map<int, std::string> levels;
  // [blocks]: tier per block, for the block and everything inside it (the longest path wins).
  std::map<std::string, std::string> block_tiers;
  // [routing]
  int cheap_max = 3;
  int medium_max = 6;
  int attempts_before_escalation = 2;
  bool self_tune = true;
  // [routing] levels_for (ADR 0026): "decisions" (default) — [levels] pick the model of the roles that
  // decide at a level (orchestrator, navigator, architect, ask); the work on a leaf (worker, tester,
  // integration tester, composer) goes by [roles] and the size of the task, escalating on failure.
  // "all": [levels] pin every role, as before.
  bool levels_for_leaves = false;
  // Escalation chain of tiers (weakest first), e.g. ["deepseek_flash", "deepseek"]; empty:
  // local → cheap → medium → strong. A tier outside the chain does not escalate.
  std::vector<std::string> escalate;
  std::string task_tier;  // [routing] task: what the chat chose for the task at hand
  // [effort]: how much a model thinks before it answers (docs/adr/0109). `task` = what the chat asks for the task at hand; a role by its
  // name; [effort.levels] and [effort.blocks] as the maps of the AIs.
  std::string task_effort;
  std::map<std::string, std::string> role_effort;
  std::map<int, std::string> level_effort;
  std::map<std::string, std::string> block_effort;
  // [agents] auto_approve: a schema change proposed in a ticket is approved at once and the
  // descent goes on, with no human in between ("Auto" in the GUI). Off by default.
  bool auto_approve = false;
  // [agents] review_changes (ADR 0026): before a change of the orchestrator is approved, each leaf
  // it changes is asked (cheap) whether the card is enough for its part; a gap sends the change back
  // to the orchestrator once. Off by default: it costs one short run per leaf of every change.
  bool review_changes = false;
  // [agents] done_needs_change (docs/adr/0031): a worker's done or fixed with no file of its block changed in
  // its run is no part done: the orchestrator hears it (Endless Sky: a Haiku worker of flight.combat.ship_event
  // reported done in one step, the plan went on without it; bugs.txt 14). On by default.
  bool done_needs_change = true;
  // [agents] tester and designer (docs/adr/0093): the chat switches them off. A tester that is off writes no new test (the
  // invariants a ticket adds, the behaviour test of an imported feature, the contract and integration tests of implement); the
  // project's existing tests still decide whether a ticket closes. A designer that is off takes no screenshot.
  bool tester_on = true;
  bool designer_on = true;
  // [design] screenshot_command: how a screenshot of the program is taken, from the project root ({out} {width} {height}
  // {wait_ms}); "" = a page project is shot by a headless browser, another project has nothing to look at. [design] browser:
  // that browser's program ("" = Chromium, Chrome, Edge, Brave or Firefox found on this computer).
  std::string design_command;
  std::string design_browser;
  // [done] (docs/adr/0123): what `karkas done` looks at besides the checks and the tests: does the program start, is its window empty, after
  // so many seconds. `start = false` for a program that must not be started by itself.
  bool done_start = true;
  int done_wait_s = 6;
  SpecConfig spec;
  EvidenceConfig evidence;
  ShopConfig shop;
  // [agents] mode (ADR 0024, ADR 0055): where the answers of the agents' model come from. "api": Karkas
  // calls the models of [models.*] itself. "mcp": an MCP client (Antigravity, Cursor, VS Code, Codex,
  // Gemini CLI, Claude Code...) answers every turn through kk_agent_next / kk_agent_act. The engine,
  // its prompts, tools, sandbox and the protocol of a ticket are the same in both.
  // "tool" (docs/adr/0123): Karkas runs no agents of its own; an ordinary chat of an AI does the work and has the schema, the checks and
  // the undo of Karkas as its tools. What `karkas init` writes for a new project of code.
  std::string agents_mode = "api";
  // [agents] client (mode mcp, ADR 0055): "any" (default) = any MCP client serves turns (any tier or
  // none works; tier names are hints). "claude" = Claude Code subagents karkas-<tier> (Anthropic tiers only).
  std::string mcp_client = "any";
  int mcp_wait_s = 1800;  // [agents] mcp_wait_s: how long one turn waits for the MCP client
  // [agents] launch (mode mcp, ADR 0029, 0055, 0075, 0076): "auto" (also written true / "on") = what a project without
  // the line gets (load_config): the headless clients of the project start, each for the turns meant for it, see
  // models::launch_clients; "" (written "off" / false) = an external MCP client serves turns; "claude" = headless Claude
  // Code (`claude -p`); "agy" = Antigravity (`agy -p`); "codex" / "gemini" / "qwen" / "opencode" = experimental
  // headless CLIs; "custom" = command built from launch_template ({prompt} {model} {tier} {run} {mcp_config} {project}).
  std::string mcp_launch;
  std::string mcp_launch_command = "claude";  // [agents] launch_command
  std::string mcp_launch_template;            // [agents] launch_template (for launch = "custom")
  double mcp_launch_budget_usd = 0;           // [agents] launch_budget_usd: --max-budget-usd of a run, 0 = none
  // The maps of both modes as written: [roles] [levels] [blocks] [routing] escalate for "api",
  // [mcp.roles] [mcp.levels] [mcp.blocks] [mcp.routing] escalate for "mcp". roles, levels,
  // block_tiers and escalate above are the maps of the active mode.
  ModelMaps api_maps, mcp_maps;
  [[nodiscard]] bool mcp() const { return agents_mode == "mcp"; }
  [[nodiscard]] bool tool() const { return agents_mode == "tool"; }
  [[nodiscard]] bool mcp_claude_only() const { return mcp_client == "claude"; }
  // The model of a role's tier: [models.<name>]. In mode mcp a name nobody defined is the client's matter (docs/adr/0055,
  // 0086): with client = "claude" it is [models.mcp_claude] (what `karkas ai connect claude` writes), without that entry
  // Claude Code's default model; with any client the name goes along as a hint. nullopt: mode api and not defined.
  [[nodiscard]] std::optional<ModelTier> role_tier(std::string_view name) const;
  // The tier of the assistant of the chat (docs/adr/0098): the one [roles] names for it, the one pinned for the project (level 0), else
  // that of the orchestrator, only where this is the strongest of the usual three the middle one: talk is no decision of the design.
  [[nodiscard]] std::string assistant_tier() const;
  // True when mode is "mcp" or any configured [models.*] tier uses provider = "mcp" (ADR 0055).
  [[nodiscard]] bool has_mcp_tier() const;
  // The section a map of the active mode is written to: "levels" → "levels" or "mcp.levels"
  // (also "roles", "blocks").
  [[nodiscard]] std::string map_section(std::string_view map) const;
  // [limits]
  int max_steps_worker = 25;
  int max_steps_navigator = 6;
  int max_steps_orchestrator = 8;
  int max_steps_architect = 30;
  int max_steps_repair = 60;  // the agent that makes a broken project build: many blocks in one run (ADR 0085)
  int max_steps_tester = 25;
  int max_steps_designer = 12;  // the designer: a few screenshots, a few files, its report (docs/adr/0093)
  int max_steps_assistant = 40;  // the assistant of the chat, for one message (docs/adr/0098); what it starts has steps of its own
  // The main chat (docs/adr/0088). 0 switches each off.
  long long chat_tokens = 100000;   // from this size on the hook of Claude Code says that a new chat is cheaper
  long long read_bytes = 24000;     // a whole code file over this is not read into the chat: in pieces (kk_code)
  long long ask_code_bytes = 12288;  // a block up to this size answers an ask with its code, without a model
  // Outside C/C++: up to so many blocks (and 200 KB of code) one agent writes and changes them all in one session instead of an agent
  // per block (docs/adr/0092); 0 = never.
  int one_session_blocks = 12;
  long long max_tokens_per_run = 0;  // token budget of one agent run; 0 = none (steps limit runs)
  int max_parallel_agents = 2;
  int max_parallel_builds = 1;
  // Builds and tests take as long as they need; one that has printed nothing for so many seconds hangs and is ended (docs/adr/0100). 0 = never.
  int silence_s = 600;
  int request_timeout_s = 300;
  int run_timeout_s = 1800;
  int max_output_tokens = 0;  // output limit of one answer; 0 = the provider's maximum
  // Optional lower output limit of the schema agents (orchestrator, navigator); 0 = off. A
  // test showed that a cut also stops reasoning that was about to decide: clear prompts serve
  // better, and a cut answer is continued from its last thoughts anyway.
  int max_output_tokens_routing = 0;
  // [cache]
  std::string cache_ttl = "5m";  // "5m" | "1h"
  // [prices]
  std::map<std::string, Price> prices;
  double cache_write_5m = 1.25;
  double cache_write_1h = 2.0;
  double cache_read = 0.1;
  // [hub] url (docs/adr/0062): the Karkas Hub for login and Karkas AI ("" = none); usually in the user's
  // ~/.config/karkas/config.toml, not in a project.
  std::string hub_url;
  // [gui]
  std::string editor_command;  // "code -g {file}:{line}"; "" = found on this computer (kk/base/editor.hpp, ADR 0073)
  std::string font;
  // [bench]
  std::string bench_hidden_tests;  // directory outside the repository (17.6)
  std::string claude_command = "claude";
  double bench_max_budget_usd = 5.0;
  int bench_max_turns = 60;

  std::vector<std::string> sources;  // files that were loaded

  [[nodiscard]] const ModelTier* tier(std::string_view name) const;
  // The model pinned for agents working on `block` ("" or "root" = the whole project):
  // [blocks] (longest prefix) first, then [levels] by the depth of the block.
  // The model pinned for a block: that of the task, [blocks], then [levels] — the latter for a leaf role only with
  // [routing] levels_for = "all". role "" = a deciding role.
  [[nodiscard]] Pin pin(std::string_view block, std::string_view role = {}) const;
  // How much an agent thinks ("" = as the model does by itself): what the task asks for, then the block, its level (as for pin()), the role,
  // last what the AI `tier` itself has.
  [[nodiscard]] std::string effort(std::string_view block, std::string_view role, std::string_view tier) const;
};

// Level of a block in the tree: number of path segments ("" / "root" = 0, "game.flow" = 2).
int block_level(std::string_view block);

// Sets (value) or erases (nullopt) one string key of karkas.toml text, keeping everything
// else (comments, order). Creates the section when missing. Keys that are not bare TOML keys
// (block paths) are quoted. Fails if the result is not valid configuration.
Result<std::string> set_config_value(std::string_view text, std::string_view section, std::string_view key,
                                     const std::optional<std::string>& value);
// Removes a whole section ("models.local") from karkas.toml text.
std::string remove_config_section(std::string_view text, std::string_view section);
// Applies set_config_value to <project>/karkas.toml (created when missing).
VoidResult write_config_value(const std::filesystem::path& project_root, std::string_view section, std::string_view key,
                              const std::optional<std::string>& value);
VoidResult erase_config_section(const std::filesystem::path& project_root, std::string_view section);

// Parses TOML text into `cfg` (overriding the fields present).
VoidResult apply_config_text(Config& cfg, std::string_view toml_text, std::string_view file);
// Copies the maps of the active mode (agents_mode) into roles, levels, block_tiers, escalate.
void activate_mode(Config& cfg);
// The API maps fitted to Claude tiers for mode "mcp" (ADR 0024): an Anthropic tier stays; any other
// tier takes the Claude tier at the same place of the escalation chain (the weakest → cheap, the
// strongest → strong). The chain of the result is the Claude tiers, weakest first.
ModelMaps mcp_maps_from_api(const Config& cfg);
// Writes `maps` as [mcp.roles] [mcp.levels] [mcp.blocks] [mcp.routing] escalate of karkas.toml text
// (the old MCP maps are replaced, everything else kept).
Result<std::string> write_mcp_maps(std::string_view text, const ModelMaps& maps);
Result<Config> load_config(const std::filesystem::path& project_root);

}  // namespace kk::project
