#pragma once
// The frame of a new target project (`karkas init`, the GUI "New project"): project.ksl,
// karkas.toml, cmake/user.cmake, .gitignore, AGENTS.md (cross-client guide), plus CLAUDE.md and
// .claude/agents/ only when Claude Code is detected (docs/adr/0055), blocks/, tests/integration/, .karkas/.
// Works in an empty folder and in a folder that already holds code (then `karkas import`).
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/generated.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

using base::GenResult;  // what a writer of files did (the cards name it so)

// What a new project is (docs/adr/0038): Auto = notes when the folder holds text notes (.txt) and no
// code, else code.
enum class ProjectKind { Auto, Code, Notes };

struct InitResult {
  std::string name;                  // project id
  bool existing_code = false;        // the folder already had code (any language, ADR 0051): next is import
  bool notes = false;                // a notes project (project.ksl: lang notes)
  std::vector<std::string> langs;    // languages of the code found there, most files first (ADR 0051)
  std::vector<std::string> imported; // notes projects: cards made for the .txt files already there
  std::vector<std::string> written;  // project-relative files created (existing ones are kept)
};

// Project id from a folder name: "Flappy-Birds" → "flappy_birds"; "" when it cannot
// start with a letter.
std::string project_id_from(std::string_view folder);

// True when the folder (outside build*/, hidden folders, third_party/, _deps/) holds C/C++ code.
bool has_code(const std::filesystem::path& dir);
// The languages of the code in `dir` (project::Language ids), most files first; build trees, vendored code
// and package caches do not count (ADR 0051).
std::vector<std::string> code_languages(const std::filesystem::path& dir);

// Writes the Karkas guide for coding agents into <root>/<filename> (default: "AGENTS.md", the
// cross-client standard read by Codex, Cursor, Gemini CLI, Antigravity, etc.; pass "CLAUDE.md"
// for Claude Code): a block between "<!-- karkas:begin -->" and "<!-- karkas:end -->", created,
// replaced or appended; the rest of the file is kept. Returns "created", "updated" or "unchanged".
Result<std::string> write_agent_guide(const std::filesystem::path& root, std::string_view filename = "AGENTS.md");

// The pins of a block for coding agents that read files directly (docs/adr/0059): <block folder>/AGENTS.md,
// and CLAUDE.md when the project has one at its root, get a section between "<!-- karkas:pins:begin" and
// "<!-- karkas:pins:end -->" with the block's pins and the nested ones above it; without pins the section
// goes, and a file left empty is removed. Imported blocks (their code lives elsewhere) are skipped.
Result<GenResult> write_block_guide(const project::Schema& schema, std::string_view block);
// The same for every block of the schema.
Result<GenResult> write_block_guides(const project::Schema& schema);

struct InitOptions {
  // Whether to also write Claude Code files (CLAUDE.md and .claude/agents/).
  // nullopt = auto: only when `claude` is found on PATH or those files already exist in the folder.
  std::optional<bool> write_claude;
};

// Claude Code subagents of the model tiers (ADR 0013): .claude/agents/karkas-<tier>.md with
// `model:` from [models.<tier>], one per Anthropic tier, so that an external Claude Code
// session can hand a block to the model kk_model_for names. Generated files (karkas:generated)
// are rewritten and the stale ones removed; a file without the marker belongs to the user.
// In mode tool there are no tiers: the subagents are the roles (docs/adr/0126), .claude/agents/karkas-<role>.md without a
// model; a role that changes neither code nor tests has no tools that write files.
Result<GenResult> write_claude_agents(const std::filesystem::path& root, const project::Config& cfg);
// The same where a generated file lies already, so that a role added later has its file; elsewhere nothing.
Result<GenResult> renew_claude_agents(const std::filesystem::path& root, const project::Config& cfg);

// The same subagents as a JSON object for `claude --agents` ({"karkas-cheap": {"description",
// "prompt", "model"}}), for sessions that do not read .claude/agents/ (claude --bare).
Result<std::string> claude_agents_json(const project::Config& cfg);

// Creates the frame in `root` (the folder is created when missing). Fails when the folder
// already holds a project.ksl or its name gives no project id.
// `lang` (MLANG-01/02): explicit language(s), e.g. "cpp", "python", "javascript html css", "rust",
// "go", or "auto". When omitted on an empty folder, the one the idea names, else `lang auto` is written so that whoever designs it
// chooses the best stack for the idea; when omitted on a folder with existing code, the code's
// languages are detected automatically.
// A notes project gets project.ksl (lang notes), blocks/ and .karkas/, and cards for the notes already in
// the folder (import_notes); nothing of a build, no guide or subagents.
Result<InitResult> init_project(const std::filesystem::path& root, std::string_view idea = "",
                                    ProjectKind kind = ProjectKind::Auto, std::string_view lang = "",
                                    InitOptions opts = {});

// The commands of karkas.toml a project whose first language is `lang` usually has (MLANG-01/02, ADR 0079): the
// ones `karkas init` sets, and the hints it leaves in comments. C++ has none: Karkas generates its build. An alias
// ("ts", "py") is its language; an unknown word or "auto" has none.
struct UsualCommands {
  std::string build, run, test;      // set by init
  std::string build_hint, run_hint;  // in comments when not set
};
UsualCommands usual_commands(std::string_view lang);

// The language the idea of a project names, "habit tracker in python" -> "python" (docs/adr/0123); "": none, or more than one. A word that means
// something else too ("go", "rust") counts after "in" or beside another language only.
std::string lang_in_idea(std::string_view idea);

// A project in `lang auto` settles on the languages of the code its blocks hold (ADR 0079), most files first, or on those that are `named`:
// they become `lang` of project.ksl with what `karkas init --lang <them>` gives a new project (C++: build
// cmake-ninja, std, test doctest; the rules when the card has none), and `[project] lang` of karkas.toml. Without
// C++ the usual commands of the first language are written where karkas.toml sets none. Nothing is written when
// the project is not in auto or its blocks hold no code yet (langs is then empty).
struct SettledLang {
  std::vector<std::string> langs;  // the languages written, empty when nothing was settled
  std::string build_command;       // the commands written to karkas.toml, "" for the ones not written
  std::string run_command;
  std::string test_command;
};
Result<SettledLang> settle_auto_lang(const std::filesystem::path& root, const std::vector<std::string>& named = {});

}  // namespace kk::edit
