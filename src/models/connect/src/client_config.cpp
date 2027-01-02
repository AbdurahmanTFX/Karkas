#include "client_config.hpp"

#include "toml_text.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

VoidResult no_text(const fs::path& file) {
  return kk::fail("mcp", fmt::format("{} is not written: it holds UTF-8 only, and the name of a folder on the way to the project or to karkas is none; rename that folder", file.string()));
}

// A byte that is no UTF-8 would come back as another one: the path of another folder.
template <class J>
VoidResult write_json(const fs::path& file, const J& j) {
  const auto text = j.dump(2, ' ', false, J::error_handler_t::replace);
  if (J::parse(text, nullptr, false) != j) return no_text(file);
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  return base::write_file(file, text + "\n");
}

}  // namespace

bool can_run(const DiscoverOptions& opts, const std::string& command) {
  if (command.empty()) return false;
  if (command.find_first_of("/\\") != std::string::npos) {
    return base::is_executable(command) || (opts.find_exe && opts.find_exe("karkas") == command);
  }
  return opts.find_exe ? !opts.find_exe(command).empty() : base::find_in_path(command) != command;
}

std::string karkas_cli_path(const std::function<std::string(const std::string&)>& find_exe) {
  if (find_exe) {
    auto p = find_exe("karkas");
    if (!p.empty()) return p;
  }
  const auto cli = project::karkas_cli();
  return cli.empty() ? std::string("karkas") : cli.string();
}

json json_karkas_entry(const fs::path& file, std::string_view top_key) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return nullptr;
  auto text = base::read_file(file);
  if (!text) return nullptr;
  const auto j = json::parse(*text, nullptr, false, true);
  const std::string key(top_key);
  if (!j.is_object() || !j.contains(key) || !j[key].is_object()) return nullptr;
  const auto& top = j[key];
  if (top.contains("karkas")) return top["karkas"];
  if (top.contains("servers") && top["servers"].is_object() && top["servers"].contains("karkas")) return top["servers"]["karkas"];
  return nullptr;
}

bool json_has_karkas_server(const fs::path& file, std::string_view top_key) { return !json_karkas_entry(file, top_key).is_null(); }

std::string entry_command(const json& entry) {
  if (!entry.is_object() || !entry.contains("command")) return {};
  const auto& c = entry["command"];
  if (c.is_string()) return c.get<std::string>();
  return c.is_array() && !c.empty() && c[0].is_string() ? c[0].get<std::string>() : std::string();
}

bool toml_has_karkas_mcp(const fs::path& file) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return false;
  auto text = base::read_file(file);
  if (!text) return false;
  return base::contains(*text, "[mcp_servers.karkas]");
}

std::string json_karkas_project(const fs::path& file, std::string_view top_key) {
  const auto e = json_karkas_entry(file, top_key);
  for (const char* list : {"args", "command"}) {
    if (!e.is_object() || !e.contains(list) || !e[list].is_array()) continue;
    const auto& a = e[list];
    for (std::size_t i = 0; i + 1 < a.size(); ++i) {
      if ((a[i] == "--project" || a[i] == "-C") && a[i + 1].is_string()) return a[i + 1].get<std::string>();
    }
  }
  return {};
}

std::string toml_karkas_command(const fs::path& file) {
  auto text = base::read_file(file);
  if (!text) return {};
  bool in = false;
  for (const auto& line : base::split(*text, '\n')) {
    const auto t = base::trim(line);
    if (t.starts_with("[")) {
      in = t.starts_with("[mcp_servers.karkas]");
    } else if (in && t.starts_with("command")) {
      const auto from = t.find_first_of("\"'");
      if (from == std::string_view::npos) return {};
      std::string out;
      for (std::size_t i = from + 1; i < t.size() && t[i] != t[from]; ++i) {
        if (t[from] == '"' && t[i] == '\\' && i + 1 < t.size()) ++i;
        out += t[i];
      }
      return out;
    }
  }
  return {};
}

bool claude_json_has_karkas(const fs::path& file, const fs::path& proj) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return false;
  auto text = base::read_file(file);
  if (!text) return false;
  auto j = json::parse(*text, nullptr, false);
  if (!j.is_object()) return false;
  auto lists_karkas = [](const json& o) {
    return o.is_object() && o.contains("mcpServers") && o["mcpServers"].is_object() && o["mcpServers"].contains("karkas");
  };
  if (lists_karkas(j)) return true;
  if (proj.empty() || !j.contains("projects") || !j["projects"].is_object()) return false;
  for (const auto& [path, p] : j["projects"].items()) {
    if (fs::path(path) == proj && lists_karkas(p)) return true;
  }
  return false;
}

VoidResult merge_json_mcp_entry(const fs::path& file, std::string_view top_key, const json& server_obj) {
  std::error_code ec;
  json root = json::object();
  if (fs::is_regular_file(file, ec)) {
    auto text = base::read_file(file);
    if (!text) return std::unexpected(text.error());
    if (!base::trim(*text).empty()) {
      auto parsed = json::parse(*text, nullptr, false);
      if (!parsed.is_object()) {
        return kk::fail("mcp", fmt::format("{} is not a valid JSON object; edit it by hand", file.string()));
      }
      root = std::move(parsed);
    }
  }
  std::string key(top_key);
  if (!root.contains(key) || !root[key].is_object()) root[key] = json::object();
  auto& top = root[key];
  // One karkas per client: an entry one level down (what `opencode mcp add` writes) is replaced where it stands.
  const bool nested = !top.contains("karkas") && top.contains("servers") && top["servers"].is_object() && top["servers"].contains("karkas");
  (nested ? top["servers"] : top)["karkas"] = server_obj;
  return write_json(file, root);
}

VoidResult replace_json_command(const fs::path& file, std::string_view top_key, const std::string& command) {
  auto text = base::read_file(file);
  if (!text) return std::unexpected(text.error());
  auto root = nlohmann::ordered_json::parse(*text, nullptr, false);
  const std::string key(top_key);
  if (!root.is_object() || !root.contains(key) || !root[key].is_object()) {
    return kk::fail("mcp", fmt::format("{} is not plain JSON; edit it by hand", file.string()));
  }
  auto& top = root[key];
  auto& servers = top.contains("karkas") ? top : top["servers"];
  if (!servers.is_object() || !servers.contains("karkas") || !servers["karkas"].contains("command")) {
    return kk::fail("mcp", fmt::format("no karkas entry with a command in {}", file.string()));
  }
  auto& was = servers["karkas"]["command"];
  if (was.is_array() && !was.empty()) {
    was[0] = command;
  } else {
    was = command;
  }
  return write_json(file, root);
}

VoidResult merge_codex_toml_mcp(const fs::path& file, const std::string& karkas_bin, const fs::path& project_root,
                                    const std::string& client_id) {
  const json paths = {karkas_bin, project_root.string()};
  if (json::parse(base::dump_json(paths), nullptr, false) != paths) return no_text(file);
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  std::string text;
  if (fs::is_regular_file(file, ec)) {
    auto r = base::read_file(file);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  // Remove existing [mcp_servers.karkas] section if present, then append cleanly.
  text = project::remove_config_section(text, "mcp_servers.karkas");
  while (text.size() >= 2 && text.ends_with("\n\n")) text.pop_back();
  if (!text.empty() && !text.ends_with('\n')) text += '\n';
  if (!text.empty()) text += '\n';
  text += "[mcp_servers.karkas]\n";
  text += "command = " + toml_quote(karkas_bin) + "\n";
  text += fmt::format("args = [\"--project\", {}, \"mcp\", \"--client\", {}]\n", toml_quote(project_root.string()),
                      toml_quote(client_id));
  return base::write_file(file, text);
}

Result<bool> remove_json_mcp_entry(const fs::path& file, std::string_view top_key, const fs::path& root) {
  if (!json_has_karkas_server(file, top_key)) return false;
  if (auto served = json_karkas_project(file, top_key); !served.empty() && fs::path(served) != root) return false;
  auto text = base::read_file(file);
  if (!text) return std::unexpected(text.error());
  auto j = json::parse(*text, nullptr, false);
  if (!j.is_object()) return kk::fail("mcp", fmt::format("{} has comments: take its karkas server out by hand", file.string()));
  const std::string key(top_key);
  if (j[key].contains("karkas")) {
    j[key].erase("karkas");
  } else {  // one level down: what `opencode mcp add` writes
    j[key]["servers"].erase("karkas");
    if (j[key]["servers"].empty()) j[key].erase("servers");
  }
  if (j[key].empty()) j.erase(key);
  if (!j.empty() && !(j.size() == 1 && j.contains("$schema"))) {
    if (auto r = write_json(file, j); !r) return std::unexpected(r.error());
    return true;
  }
  std::error_code ec;
  fs::remove(file, ec);
  if (const auto dir = file.parent_path(); dir != root && dir.parent_path() == root && fs::is_empty(dir, ec)) fs::remove(dir, ec);
  return true;
}

fs::path claude_settings(const fs::path& root) { return root / ".claude" / "settings.json"; }

std::string hook_command(const std::string& cli, const ClaudeHook& h) { return "\"" + fs::path(cli).generic_string() + "\"" + std::string(h.command); }

bool is_our_hook(const nlohmann::ordered_json& h) {
  if (!h.is_object() || !h.contains("command") || !h["command"].is_string()) return false;
  const auto c = h["command"].get<std::string>();
  return base::contains(c, "karkas") && std::any_of(kClaudeHooks.begin(), kClaudeHooks.end(), [&](const auto& x) { return c.ends_with(x.command); });
}

Result<bool> edit_claude_settings(const fs::path& root, const std::function<bool(nlohmann::ordered_json&)>& edit) {
  using ojson = nlohmann::ordered_json;
  const auto file = claude_settings(root);
  std::error_code ec;
  ojson j = ojson::object();
  if (fs::is_regular_file(file, ec)) {
    auto text = base::read_file(file);
    if (!text) return std::unexpected(text.error());
    if (!base::trim(*text).empty()) j = ojson::parse(*text, nullptr, false);
  }
  const ojson was = j;
  if (!j.is_object() || !edit(j)) return kk::fail("mcp", fmt::format("{} is not the plain JSON Karkas can change", file.string()));
  if (j == was) return false;
  if (j.empty()) {
    fs::remove(file, ec);
    if (fs::is_empty(file.parent_path(), ec)) fs::remove(file.parent_path(), ec);
    return true;
  }
  if (auto r = write_json(file, j); !r) return std::unexpected(r.error());
  return true;
}

Result<bool> set_claude_hooks(const fs::path& root, const std::string& cli) {
  using ojson = nlohmann::ordered_json;
  return edit_claude_settings(root, [&](ojson& j) {
    if (j.contains("hooks") && !j["hooks"].is_object()) return false;
    for (const auto& h : kClaudeHooks) {  // the old ones go first: an event may have several of ours
      if (j.contains("hooks") && j["hooks"].contains(h.event)) {
        auto& list = j["hooks"][h.event];
        if (!list.is_array()) return false;
        const bool had = !list.empty();
        for (std::size_t i = list.size(); i-- > 0;) {
          if (!list[i].is_object() || !list[i].contains("hooks") || !list[i]["hooks"].is_array()) continue;
          auto& hooks = list[i]["hooks"];
          const auto before = hooks.size();
          for (std::size_t k = hooks.size(); k-- > 0;) {
            if (is_our_hook(hooks[k])) hooks.erase(k);
          }
          if (hooks.empty() && before > 0) list.erase(i);
        }
        if (list.empty() && had) j["hooks"].erase(h.event);
        if (j["hooks"].empty()) j.erase("hooks");
      }
    }
    if (cli.empty()) return true;
    for (const auto& h : kClaudeHooks) {
      ojson entry = ojson::object();
      if (*h.matcher != '\0') entry["matcher"] = h.matcher;
      entry["hooks"] = ojson::array({ojson{{"type", "command"}, {"command", hook_command(cli, h)}, {"timeout", 20}}});
      j["hooks"][h.event].push_back(entry);
    }
    return true;
  });
}

Result<bool> remove_codex_toml_mcp(const fs::path& file, const fs::path& root) {
  if (!toml_has_karkas_mcp(file)) return false;
  auto text = base::read_file(file);
  if (!text) return std::unexpected(text.error());
  std::string rest = project::remove_config_section(*text, "mcp_servers.karkas");
  while (rest.size() >= 2 && rest.ends_with("\n\n")) rest.pop_back();
  if (!base::trim(rest).empty()) {
    if (auto r = base::write_file(file, rest); !r) return std::unexpected(r.error());
    return true;
  }
  std::error_code ec;
  fs::remove(file, ec);
  if (const auto dir = file.parent_path(); dir.parent_path() == root && fs::is_empty(dir, ec)) fs::remove(dir, ec);
  return true;
}

}  // namespace kk::models
