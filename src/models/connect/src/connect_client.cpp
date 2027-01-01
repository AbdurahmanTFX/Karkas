#include "kk/models/connect_client.hpp"

#include "client_config.hpp"
#include "toml_text.hpp"

#include <algorithm>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/machine.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::string generic_mcp_snippet(const fs::path& project_root, const std::function<std::string(const std::string&)>& find_exe) {
  std::string kbin = karkas_cli_path(find_exe);
  json j = {{"mcpServers", {{"karkas", {{"command", kbin}, {"args", {"--project", project_root.string(), "mcp"}}}}}}};
  return base::dump_json(j, 2) + "\n";
}

Result<McpConnectResult> connect_mcp_client(const fs::path& project_root, std::string_view client_id, const DiscoverOptions& env,
                                                bool switch_mode) {
  if (project_root.empty()) return kk::fail("mcp", "no project directory specified");
  const fs::path root = base::normalize(project_root);
  const fs::path home = home_of(env);
  const fs::path cfg_home = config_home_of(env);
  const std::string kbin = karkas_cli_path(env.find_exe);
  const std::string id(client_id);

  McpConnectResult out;
  const std::string client_label = mcp_client_name(id);
  // A config file read by one client only names that client (`mcp --client <id>`): the server then takes only the
  // turns meant for it (ADR 0056). The shared .mcp.json does not: its readers say who they are in initialize.
  json args_shared = {"--project", root.string(), "mcp"};
  json args_own = {"--project", root.string(), "mcp", "--client", id};
  json stdio_shared = {{"type", "stdio"}, {"command", kbin}, {"args", args_shared}};
  json stdio_own = {{"type", "stdio"}, {"command", kbin}, {"args", args_own}};
  json simple_own = {{"command", kbin}, {"args", args_own}};
  std::string replaced;  // a global config's karkas entry that served another project

  auto merge = [&](const fs::path& file, std::string_view key, const json& entry) -> VoidResult {
    out.config_file = file;
    replaced = json_karkas_project(file, key);
    if (replaced == root.string()) replaced.clear();
    return merge_json_mcp_entry(file, key, entry);
  };

  if (id == "claude") {
    if (auto r = merge(root / ".mcp.json", "mcpServers", stdio_shared); !r) return std::unexpected(r.error());
    out.next_step = "Open Claude Code in this project and approve the karkas MCP server, then say: \"serve the karkas agents\" "
                    "(or set [agents] launch = \"claude\" for automatic headless sessions).";
  } else if (id == "agy") {
    if (auto r = merge(home / ".gemini" / "config" / "mcp_config.json", "mcpServers", simple_own); !r) return std::unexpected(r.error());
    out.next_step = "Restart or reload Antigravity so it picks up the karkas MCP server, then ask it to serve Karkas agents "
                    "(kk_agent_next / kk_agent_act).";
  } else if (id == "cursor") {
    if (auto r = merge(root / ".cursor" / "mcp.json", "mcpServers", simple_own); !r) return std::unexpected(r.error());
    out.next_step = "Open this project in Cursor, enable the karkas MCP server in Cursor Settings -> MCP, then ask the agent to "
                    "serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "windsurf") {
    if (auto r = merge(home / ".codeium" / "windsurf" / "mcp_config.json", "mcpServers", simple_own); !r) {
      return std::unexpected(r.error());
    }
    out.next_step = "Refresh MCP servers in Windsurf, then ask Cascade to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "vscode") {
    if (auto r = merge(root / ".vscode" / "mcp.json", "servers", stdio_own); !r) return std::unexpected(r.error());
    out.next_step = "Open this project in VS Code (Agent mode), start the karkas server from .vscode/mcp.json, then ask Copilot "
                    "to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "gemini") {
    if (auto r = merge(root / ".gemini" / "settings.json", "mcpServers", simple_own); !r) return std::unexpected(r.error());
    out.next_step = "Start `gemini` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "codex") {
    out.config_file = root / ".codex" / "config.toml";
    if (auto r = merge_codex_toml_mcp(out.config_file, kbin, root, id); !r) return std::unexpected(r.error());
    out.next_step = "Start `codex` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "opencode") {
    json oc_entry = {{"type", "local"}, {"command", {kbin, "--project", root.string(), "mcp", "--client", id}}, {"enabled", true}};
    if (auto r = merge(root / "opencode.json", "mcp", oc_entry); !r) return std::unexpected(r.error());
    out.next_step = "Start `opencode` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "qwen") {
    if (auto r = merge(root / ".qwen" / "settings.json", "mcpServers", simple_own); !r) return std::unexpected(r.error());
    out.next_step = "Start `qwen` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (id == "goose") {
    // Goose keeps its extensions in its own YAML (~/.config/goose/config.yaml), not in .mcp.json: Karkas does not
    // edit that file, the user adds the extension once.
    out.config_file = cfg_home / "goose" / "config.yaml";
    out.next_step = fmt::format("Run `goose configure` -> Add Extension -> Command-line Extension, name karkas, command: "
                                "{} --project {} mcp --client goose; then ask Goose to serve Karkas turns (kk_agent_next / "
                                "kk_agent_act).",
                                kbin, root.string());
  } else if (id == "generic") {
    if (auto r = merge(root / ".mcp.json", "mcpServers", stdio_shared); !r) return std::unexpected(r.error());
    out.next_step = "Point your MCP client at .mcp.json (or configure command `" + kbin + " --project " + root.string() +
                    " mcp`), then ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else {
    std::vector<std::string> ids;
    for (const auto& k : mcp_client_kinds()) ids.push_back(k.id);
    return kk::fail("mcp", fmt::format("unknown MCP client '{}' (supported: {})", id, base::join(ids, ", ")));
  }
  out.summary = id == "goose" ? std::string("Goose: add the karkas extension by hand (see next)")
                              : fmt::format("Registered Karkas MCP server for {} in {}", client_label, out.config_file.string());
  if (!can_run(env, kbin)) {
    out.summary += fmt::format(" (warning: the karkas program was not found next to this one or on PATH, so {} cannot start it yet)", client_label);
  }
  if (!replaced.empty()) {
    // One karkas entry per global config: it now serves this project, not the other one.
    out.summary += fmt::format(" (it replaced the entry of {}: {} keeps one karkas server for all projects)", replaced, client_label);
  }

  if (id == "claude") {
    if (auto h = set_claude_hooks(root, kbin); h) {
      out.summary += "; hooks in .claude/settings.json: a new chat starts with where the work stands (`karkas now`), a long one is said, a big code "
                     "file is read in pieces, each message takes a snapshot (`karkas undo`)";
    } else {
      out.next_step += fmt::format("\nThe hook that tells a new chat where the work stands was not written ({}): add a SessionStart hook "
                                   "with the command {}",
                                   h.error().message, hook_command(kbin, kClaudeHooks[0]));
    }
  }

  // Where the AI of the user does the work Karkas has no agents of its own, so no tier for them (docs/adr/0123).
  if (const auto cfg = project::load_config(root); cfg && cfg->tool()) {
    for (const std::string_view then : {", then say:", ", then ask", "; then ask", " and ask it"}) out.next_step = out.next_step.substr(0, out.next_step.find(then));
    out.next_step += ", then tell it in its own chat what you want done.";
    return out;
  }

  // A selectable MCP tier [models.mcp_<client>] for any level, block or role (ADR 0055). Its model stays the user's:
  // an MCP tier needs none (the client runs its own), so a model set by hand is kept.
  out.tier_name = "mcp_" + id;
  std::string sec = "models." + out.tier_name;
  if (auto r = project::write_config_value(root, sec, "provider", std::string("mcp")); !r) return std::unexpected(r.error());
  if (auto r = project::write_config_value(root, sec, "client", id); !r) return std::unexpected(r.error());

  if (switch_mode) {
    if (auto r = project::write_config_value(root, "agents", "mode", std::string("mcp")); !r) return std::unexpected(r.error());
    if (auto r = project::write_config_value(root, "agents", "client", std::string(id == "claude" ? "claude" : "any")); !r) {
      return std::unexpected(r.error());
    }
  }
  return out;
}

Result<McpDisconnectResult> disconnect_mcp_client(const fs::path& project_root, std::string_view client_id,
                                                      const DiscoverOptions& env) {
  if (project_root.empty()) return kk::fail("mcp", "no project directory specified");
  const fs::path root = base::normalize(project_root);
  const fs::path home = home_of(env);
  const std::string id(client_id);
  const auto& kinds = mcp_client_kinds();
  if (std::none_of(kinds.begin(), kinds.end(), [&](const auto& k) { return k.id == id; })) {
    std::vector<std::string> ids;
    for (const auto& k : kinds) ids.push_back(k.id);
    return kk::fail("mcp", fmt::format("unknown MCP client '{}' (supported: {})", id, base::join(ids, ", ")));
  }
  McpDisconnectResult out;
  out.tier_name = "mcp_" + id;

  // karkas.toml first, checked before any file changes: the tier, the pins that name it, launch and client.
  const fs::path toml_path = root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = base::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  project::Config was;
  if (auto r = project::apply_config_text(was, text, toml_path.string()); !r) return std::unexpected(r.error());
  auto erase = [&](const std::string& sec, const std::string& key) -> VoidResult {
    auto r = project::set_config_value(text, sec, key, std::nullopt);
    if (!r) return std::unexpected(r.error());
    text = std::move(*r);
    return {};
  };
  std::vector<std::string> escalations;
  if (auto r = unpin_tiers(text, was, {out.tier_name}, out.unpinned, escalations); !r) return std::unexpected(r.error());
  if (was.mcp_launch == id) {
    if (auto r = erase("agents", "launch"); !r) return std::unexpected(r.error());
  }
  if (id == "claude" && was.mcp_client == "claude") {
    if (auto r = project::set_config_value(text, "agents", "client", std::string("any")); r) {
      text = std::move(*r);
    } else {
      return std::unexpected(r.error());
    }
  }
  text = project::remove_config_section(text, "models." + out.tier_name);
  project::Config probe;
  if (auto r = project::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());

  // The file connect_mcp_client wrote for the client.
  fs::path file;
  std::string key = "mcpServers";
  if (id == "claude" || id == "generic") {
    file = root / ".mcp.json";
  } else if (id == "agy") {
    file = home / ".gemini" / "config" / "mcp_config.json";
  } else if (id == "cursor") {
    file = root / ".cursor" / "mcp.json";
  } else if (id == "windsurf") {
    file = home / ".codeium" / "windsurf" / "mcp_config.json";
  } else if (id == "vscode") {
    file = root / ".vscode" / "mcp.json";
    key = "servers";
  } else if (id == "gemini" || id == "qwen") {
    file = root / ("." + id) / "settings.json";
  } else if (id == "opencode") {
    file = root / "opencode.json";
    key = "mcp";
  } else if (id == "codex") {
    file = root / ".codex" / "config.toml";
  }
  if (!file.empty()) {
    auto removed = id == "codex" ? remove_codex_toml_mcp(file, root) : remove_json_mcp_entry(file, key, root);
    if (!removed) return std::unexpected(removed.error());
    if (*removed) out.config_file = file;
  }
  // Settings Karkas cannot read have no hook of its own writing.
  if (id == "claude") (void)set_claude_hooks(root, {});
  if (fs::exists(toml_path) || !text.empty()) {
    if (auto r = base::write_file(toml_path, text); !r) return std::unexpected(r.error());
  }

  const std::string name = mcp_client_name(id);
  out.summary = out.config_file.empty() ? fmt::format("Removed [models.{}]", out.tier_name)
                                        : fmt::format("Removed the karkas MCP server of {} from {} and [models.{}]", name,
                                                      out.config_file.string(), out.tier_name);
  if (!out.unpinned.empty()) out.summary += fmt::format("; back to their defaults: {}", base::join(out.unpinned, ", "));
  // What the client registered itself, Karkas does not edit: say how it goes.
  DiscoverOptions now = env;
  now.project_root = root;
  for (const auto& c : discover_clients(now)) {
    if (c.id != id || !c.connected) continue;
    const std::string how = id == "claude"   ? "run `claude mcp remove karkas` (with `-s user` for a server of every project)"
                             : id == "codex" ? "run `codex mcp remove karkas`"
                             : id == "gemini" ? "run `gemini mcp remove -s user karkas`"
                             : id == "qwen"  ? "run `qwen mcp remove karkas`"
                             : id == "goose" ? "remove the karkas extension with `goose configure`"
                                             : "remove the karkas server in its MCP settings";
    out.next_step = fmt::format("{} still has a karkas server for this project that it registered itself: {}.", name, how);
  }
  if (!escalations.empty()) {
    if (!out.next_step.empty()) out.next_step += "\n";
    out.next_step += fmt::format("Take {} out of {} in karkas.toml.", out.tier_name, base::join(escalations, ", "));
  }
  return out;
}

std::vector<McpRepair> repair_mcp_entries(const fs::path& project_root, const DiscoverOptions& env) {
  std::vector<McpRepair> out;
  if (project_root.empty()) return out;
  DiscoverOptions opts = env;
  opts.project_root = base::normalize(project_root);
  const std::string cli = karkas_cli_path(opts.find_exe);
  for (const auto& c : discover_clients(opts)) {
    if (!c.connected || c.dead_command.empty()) continue;
    const std::string_view key = c.id == "vscode" ? "servers" : c.id == "opencode" ? "mcp" : "mcpServers";
    // Only an entry that names this project is Karkas's own (connect_mcp_client wrote it): any other is the user's.
    const bool toml = c.id == "codex";
    if (toml ? c.entry_path != c.config_path : fs::path(json_karkas_project(c.entry_path, key)) != opts.project_root) continue;
    McpRepair r{c.id, c.entry_path, c.dead_command, cli, {}};
    if (!can_run(opts, cli)) {
      r.error = "the karkas program was not found next to this one or on PATH";
    } else if (auto w = toml ? merge_codex_toml_mcp(c.entry_path, cli, opts.project_root, c.id) : replace_json_command(c.entry_path, key, cli);
               !w) {
      r.error = w.error().message;
    } else if (std::error_code ec; c.id == "claude" && fs::exists(claude_settings(opts.project_root), ec)) {
      // The hook starts the same program; one the user took out stays out.
      auto text = base::read_file(claude_settings(opts.project_root));
      if (text && base::contains(*text, kClaudeHooks[0].command)) (void)set_claude_hooks(opts.project_root, cli);
    }
    out.push_back(std::move(r));
  }
  return out;
}

bool keeps_by_hook(const std::filesystem::path& project_root, std::string_view client_id) {
  const auto text = client_id == "claude" ? base::read_file(claude_settings(project_root)) : Result<std::string>();
  return text && base::contains(*text, kSnapshotHook);
}

VoidResult set_claude_chat_model(const std::filesystem::path& project_root, const std::string& model) {
  auto r = edit_claude_settings(base::normalize(project_root), [&](nlohmann::ordered_json& j) {
    if (model.empty()) {
      j.erase("model");
    } else {
      j["model"] = model;
    }
    return true;
  });
  if (!r) return std::unexpected(r.error());
  return {};
}

}  // namespace kk::models
