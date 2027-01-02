#pragma once
// The karkas entry in the config files of the MCP clients (JSON, Codex's TOML, the settings of Claude Code): found, written, taken out.
#include <array>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#include "kk/base/error.hpp"
#include "kk/models/clients.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

// The hooks of Claude Code (docs/adr/0087, 0088, 0123), in the project's .claude/settings.json: next to .mcp.json, and not in
// settings.local.json, which the sessions Karkas starts for its agents read too.
struct ClaudeHook {
  const char* event;
  const char* matcher;
  std::string_view command;  // after the program
};

inline constexpr std::string_view kSnapshotHook = " snapshot --hook";
constexpr std::array<ClaudeHook, 5> kClaudeHooks = {{
    {"SessionStart", "startup|clear|compact", " now --hook"},  // where the work stands; not on resume: that chat has it
    {"Stop", "", " chat --stop-hook"},                         // the chat has grown: time for a new one
    {"Stop", "", " done --hook"},                              // files were changed and nobody looked whether it works
    {"UserPromptSubmit", "", kSnapshotHook},                   // the project before each task, for karkas undo and kk_done
    {"PreToolUse", "Read", " chat --read-hook"},               // a whole big code file: in pieces
}};

// An MCP client can start `command` of a config file's karkas entry: an executable file, or a name PATH has (the client
// looks nowhere else).
bool can_run(const DiscoverOptions& opts, const std::string& command);

std::string karkas_cli_path(const std::function<std::string(const std::string&)>& find_exe);

// The karkas server of a client's JSON config, null when it has none: under `top_key`, or one level down in "servers"
// (what `opencode mcp add` writes; OpenCode reads both). Comments are allowed (opencode.jsonc).
json json_karkas_entry(const fs::path& file, std::string_view top_key);

bool json_has_karkas_server(const fs::path& file, std::string_view top_key);

// The program an entry starts: "command", or the first of its command array (OpenCode); "" when it names none.
std::string entry_command(const json& entry);

bool toml_has_karkas_mcp(const fs::path& file);

// The project a config file's karkas server serves ("" when it has none): the value after "--project" (or -C) in its
// args (or in its command array, OpenCode).
std::string json_karkas_project(const fs::path& file, std::string_view top_key);

// The command of [mcp_servers.karkas] in Codex's TOML ("" when it has none), as merge_codex_toml_mcp writes it.
std::string toml_karkas_command(const fs::path& file);

// Claude Code's own registry (~/.claude.json): `claude mcp add` stores a server for the user ("mcpServers") or for one
// project ("projects" -> "<path>" -> "mcpServers").
bool claude_json_has_karkas(const fs::path& file, const fs::path& proj);

VoidResult merge_json_mcp_entry(const fs::path& file, std::string_view top_key, const json& server_obj);

// Puts `command` in place of the program a JSON config's karkas entry starts; the rest of the file and its order stay.
VoidResult replace_json_command(const fs::path& file, std::string_view top_key, const std::string& command);

VoidResult merge_codex_toml_mcp(const fs::path& file, const std::string& karkas_bin, const fs::path& project_root,
                                    const std::string& client_id);

// Takes the karkas server out of a client's JSON config: false when it has none, or when it serves another project
// (a global config). A file left with nothing but an empty server list goes, and so does an empty folder of the
// project it was in (.cursor, .vscode, ...).
Result<bool> remove_json_mcp_entry(const fs::path& file, std::string_view top_key, const fs::path& root);

fs::path claude_settings(const fs::path& root);

std::string hook_command(const std::string& cli, const ClaudeHook& h);

bool is_our_hook(const nlohmann::ordered_json& h);

// Changes the settings of the project's Claude Code; the order of the file and what is not touched stay. A file that gets
// empty goes. True when it changed.
Result<bool> edit_claude_settings(const fs::path& root, const std::function<bool(nlohmann::ordered_json&)>& edit);

// Writes the hooks with the program `cli`, "" takes them out.
Result<bool> set_claude_hooks(const fs::path& root, const std::string& cli);

// The same for Codex's TOML ([mcp_servers.karkas]).
Result<bool> remove_codex_toml_mcp(const fs::path& file, const fs::path& root);

}  // namespace kk::models
