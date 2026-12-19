#include "kk/models/discover.hpp"

#include "client_config.hpp"
#include "toml_text.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/machine.hpp"

namespace kk::models {

namespace fs = std::filesystem;

std::vector<DiscoveredClient> discover_clients(const DiscoverOptions& opts) {
  struct {
    std::vector<DiscoveredClient> clients;
  } res;
  const fs::path home = home_of(opts);
  const fs::path cfg_home = config_home_of(opts);
  std::error_code ec;
  const fs::path proj = opts.project_root.empty() ? fs::path() : base::normalize(opts.project_root);
  const std::string kbin = karkas_cli_path(opts.find_exe);
  const std::string proj_arg = proj.empty() ? "$PWD" : proj.string();

  auto add_client = [&](DiscoveredClient c, const std::vector<std::string>& bins, const std::vector<fs::path>& dirs,
                        std::string_view json_top_key, bool is_toml = false) {
    for (const auto& b : bins) {
      auto resolved = exe_find(opts, b);
      if (!resolved.empty()) {
        c.binary = resolved;
        c.found = true;
        break;
      }
    }
    if (!c.found) {
      for (const auto& dir : dirs) {
        if (fs::exists(dir, ec)) {
          c.found = true;
          c.status = dir.string();
          break;
        }
      }
    }
    if (c.found && !c.binary.empty()) c.status = c.binary;
    if (!c.found && c.status.empty()) c.status = "not found";
    // An entry whose program cannot be started connects nothing: the client then runs without Karkas's tools and does
    // not say so (ADR 0084).
    auto entry_runs = [&](const fs::path& file, const std::string& command) {
      c.entry_path = file;
      if (!command.empty() && !can_run(opts, command)) c.dead_command = command;
    };
    if (!c.config_path.empty()) {
      if (is_toml) {
        c.connected = toml_has_karkas_mcp(c.config_path);
        if (c.connected) entry_runs(c.config_path, toml_karkas_command(c.config_path));
        // `codex mcp add` writes the user's ~/.codex/config.toml.
        if (!c.connected) {
          auto user = home / ".codex" / "config.toml";
          auto text = base::read_file(user);
          // A Windows path has its backslashes doubled in a TOML string.
          const auto quoted = toml_quote(proj.string());
          c.connected = toml_has_karkas_mcp(user) && text &&
                        (proj.empty() || !base::contains(*text, "--project") || base::contains(*text, proj.string()) ||
                         base::contains(*text, quoted.substr(1, quoted.size() - 2)));
          if (c.connected) entry_runs(user, toml_karkas_command(user));
        }
      } else if (json_top_key.empty()) {
        // Goose's YAML: an extension that runs karkas for this project.
        auto text = base::read_file(c.config_path);
        c.connected = text && base::contains(*text, "karkas") && (proj.empty() || base::contains(*text, proj.string()));
      } else if (json_has_karkas_server(c.config_path, json_top_key)) {
        // A global config (Antigravity, Windsurf) holds one karkas entry: connected only when it serves this project.
        auto served = json_karkas_project(c.config_path, json_top_key);
        c.connected = proj.empty() || served.empty() || fs::path(served) == proj;
        if (!c.connected) c.status += fmt::format(" (karkas serves {})", served);
        if (c.connected) entry_runs(c.config_path, entry_command(json_karkas_entry(c.config_path, json_top_key)));
      }
      // The client's own registration command writes a user-level file: `claude mcp add` (~/.claude.json, per project
      // or for the user), `gemini mcp add -s user`, Cursor's and Qwen's global mcp.json / settings.json.
      if (!c.connected) {
        if (c.id == "claude") {
          c.connected = claude_json_has_karkas(home / ".claude.json", proj);
        } else if (c.id == "gemini" || c.id == "qwen" || c.id == "cursor") {
          auto user = c.id == "cursor" ? home / ".cursor" / "mcp.json" : home / ("." + c.id) / "settings.json";
          if (json_has_karkas_server(user, "mcpServers")) {
            auto served = json_karkas_project(user, "mcpServers");
            c.connected = proj.empty() || served.empty() || fs::path(served) == proj;
            if (c.connected) entry_runs(user, entry_command(json_karkas_entry(user, "mcpServers")));
          }
        } else if (c.id == "opencode") {
          // OpenCode's own config is in ~/.config on every system, Windows included.
          for (const auto& dir : {home / ".config" / "opencode", cfg_home / "opencode"}) {
            for (const char* name : {"opencode.jsonc", "opencode.json"}) {
              if (c.connected || !json_has_karkas_server(dir / name, "mcp")) continue;
              auto served = json_karkas_project(dir / name, "mcp");
              c.connected = proj.empty() || served.empty() || fs::path(served) == proj;
              if (c.connected) entry_runs(dir / name, entry_command(json_karkas_entry(dir / name, "mcp")));
            }
          }
        }
      }
      if (!c.dead_command.empty()) {
        c.status += fmt::format(" (cannot start Karkas: {} names \"{}\", which is not there)", c.entry_path.string(), c.dead_command);
      }
    }
    res.clients.push_back(std::move(c));
  };

  {
    DiscoveredClient c;
    c.id = "claude";
    c.name = "Claude Code";
    c.config_path = proj.empty() ? fs::path(".mcp.json") : proj / ".mcp.json";
    c.can_launch = true;
    c.launch_mode = "claude";
    c.manual_hint = fmt::format("claude mcp add karkas -- {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"claude"}, {home / ".claude"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "agy";
    c.name = "Antigravity";
    c.config_path = home / ".gemini" / "config" / "mcp_config.json";
    c.can_launch = true;  // agy -p (ADR 0076): its MCP config is the user's, the session finds karkas there
    c.launch_mode = "agy";
    c.manual_hint = "Add karkas to ~/.gemini/config/mcp_config.json";
    add_client(std::move(c), {"agy"}, {home / ".gemini" / "antigravity", home / ".gemini" / "antigravity-cli"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "codex";
    c.name = "OpenAI Codex CLI";
    c.config_path = proj.empty() ? fs::path(".codex/config.toml") : proj / ".codex" / "config.toml";
    c.can_launch = true;
    c.launch_experimental = true;
    c.launch_mode = "codex";
    c.manual_hint = fmt::format("codex mcp add karkas -- {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"codex"}, {home / ".codex"}, "", true);
  }
  {
    DiscoveredClient c;
    c.id = "gemini";
    c.name = "Gemini CLI";
    c.config_path = proj.empty() ? fs::path(".gemini/settings.json") : proj / ".gemini" / "settings.json";
    c.can_launch = true;
    c.launch_experimental = true;
    c.launch_mode = "gemini";
    c.manual_hint = fmt::format("gemini mcp add karkas {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"gemini"}, {home / ".gemini" / "settings.json"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "cursor";
    c.name = "Cursor";
    c.config_path = proj.empty() ? fs::path(".cursor/mcp.json") : proj / ".cursor" / "mcp.json";
    c.manual_hint = "Write .cursor/mcp.json in the project root";
    add_client(std::move(c), {"cursor", "cursor-agent"}, {home / ".cursor"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "windsurf";
    c.name = "Windsurf";
    c.config_path = home / ".codeium" / "windsurf" / "mcp_config.json";
    c.manual_hint = "Add karkas to ~/.codeium/windsurf/mcp_config.json";
    add_client(std::move(c), {"windsurf"}, {home / ".codeium" / "windsurf"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "vscode";
    c.name = "VS Code (MCP / Copilot)";
    c.config_path = proj.empty() ? fs::path(".vscode/mcp.json") : proj / ".vscode" / "mcp.json";
    c.manual_hint = "Write .vscode/mcp.json in the project root";
    add_client(std::move(c), {"code", "code-insiders", "codium"}, {cfg_home / "Code", cfg_home / "VSCodium"}, "servers");
  }
  {
    DiscoveredClient c;
    c.id = "opencode";
    c.name = "OpenCode";
    c.config_path = proj.empty() ? fs::path("opencode.json") : proj / "opencode.json";
    c.can_launch = true;  // opencode run (ADR 0076)
    c.launch_experimental = true;
    c.launch_mode = "opencode";
    c.manual_hint = "Write opencode.json in the project root";
    add_client(std::move(c), {"opencode"}, {home / ".config" / "opencode", cfg_home / "opencode"}, "mcp");
  }
  {
    DiscoveredClient c;
    c.id = "qwen";
    c.name = "Qwen Code";
    c.config_path = proj.empty() ? fs::path(".qwen/settings.json") : proj / ".qwen" / "settings.json";
    c.can_launch = true;  // qwen -p (ADR 0076)
    c.launch_experimental = true;
    c.launch_mode = "qwen";
    c.manual_hint = "Write .qwen/settings.json in the project root";
    add_client(std::move(c), {"qwen"}, {home / ".qwen"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "goose";
    c.name = "Goose";
    c.config_path = cfg_home / "goose" / "config.yaml";
    c.manual_hint = fmt::format("Run `goose configure` -> Add Extension -> Command-line Extension: {} --project \"{}\" mcp --client goose",
                                kbin, proj_arg);
    add_client(std::move(c), {"goose"}, {cfg_home / "goose"}, "");
  }
  {
    DiscoveredClient c;
    c.id = "generic";
    c.name = "Any MCP client (.mcp.json)";
    c.config_path = proj.empty() ? fs::path(".mcp.json") : proj / ".mcp.json";
    c.found = false;
    c.connected = !proj.empty() && json_has_karkas_server(c.config_path, "mcpServers");
    c.status = "standard .mcp.json";
    if (c.connected) {
      c.entry_path = c.config_path;
      const auto command = entry_command(json_karkas_entry(c.config_path, "mcpServers"));
      if (!command.empty() && !can_run(opts, command)) c.dead_command = command;
    }
    c.manual_hint = fmt::format("{} --project \"{}\" mcp", kbin, proj_arg);
    res.clients.push_back(std::move(c));
  }

  // Sort clients: found first, keeping generic last.
  std::stable_sort(res.clients.begin(), res.clients.end(), [](const DiscoveredClient& a, const DiscoveredClient& b) {
    auto rank = [](const DiscoveredClient& x) {
      if (x.id == "generic") return 2;
      return x.found ? 0 : 1;
    };
    return rank(a) < rank(b);
  });

  return std::move(res.clients);
}

}  // namespace kk::models
