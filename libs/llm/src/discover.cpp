#include "kk/llm/discover.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <functional>
#include <cctype>
#include <cstdlib>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>

#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/hub.hpp"

namespace kk::llm {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::optional<std::string> env_get(const DiscoverOptions& opts, std::string_view name) {
  if (name.empty()) return std::nullopt;
  if (opts.get_env) {
    auto v = opts.get_env(name);
    if (v && !v->empty()) return v;
    return std::nullopt;
  }
  const char* v = std::getenv(std::string(name).c_str());
  if (v != nullptr && *v != '\0') return std::string(v);
  return std::nullopt;
}

std::string exe_find(const DiscoverOptions& opts, const std::string& name) {
  if (name.empty()) return {};
  if (opts.find_exe) return opts.find_exe(name);
  return core::find_installed(name);  // in PATH, or where npm, fnm and the clients' installers put it (ADR 0084)
}

// An MCP client can start `command` of a config file's karkas entry: an executable file, or a name PATH has (the client
// looks nowhere else).
bool can_run(const DiscoverOptions& opts, const std::string& command) {
  if (command.empty()) return false;
  if (command.find_first_of("/\\") != std::string::npos) {
    return core::is_executable(command) || (opts.find_exe && opts.find_exe("karkas") == command);
  }
  return opts.find_exe ? !opts.find_exe(command).empty() : core::find_in_path(command) != command;
}

fs::path home_of(const DiscoverOptions& opts) {
  return opts.home ? *opts.home : core::home_dir();
}

fs::path config_home_of(const DiscoverOptions& opts) {
  return opts.config_home ? *opts.config_home : core::config_home();
}

std::string strip_trailing_slash(std::string s) {
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
}

std::string karkas_cli_path(const std::function<std::string(const std::string&)>& find_exe) {
  if (find_exe) {
    auto p = find_exe("karkas");
    if (!p.empty()) return p;
  }
  const auto cli = core::karkas_cli();
  return cli.empty() ? std::string("karkas") : cli.string();
}

bool is_embedding_model(std::string_view name) {
  auto low = core::to_lower(std::string(name));
  return core::contains(low, "embed") || core::contains(low, "bge-") || core::contains(low, "rerank") ||
         core::contains(low, "whisper") || core::contains(low, "tts") || core::contains(low, "moderation");
}

// Rough heuristic size in billions of parameters from model tag (e.g. "qwen2.5-coder:32b" -> 32).
int model_param_score(std::string_view name) {
  auto low = core::to_lower(std::string(name));
  int best = 0;
  for (std::size_t i = 0; i < low.size(); ++i) {
    if (!std::isdigit(static_cast<unsigned char>(low[i]))) continue;
    std::size_t j = i;
    int val = 0;
    while (j < low.size() && std::isdigit(static_cast<unsigned char>(low[j]))) {
      val = val * 10 + (low[j] - '0');
      ++j;
    }
    if (j < low.size() && low[j] == 'b' && (j + 1 == low.size() || !std::isalnum(static_cast<unsigned char>(low[j + 1])))) {
      best = std::max(best, val);
    }
    i = j;
  }
  return best;
}

bool is_coder_model(std::string_view name) {
  auto low = core::to_lower(std::string(name));
  return core::contains(low, "coder") || core::contains(low, "code") || core::contains(low, "deepseek") ||
         core::contains(low, "qwen") || core::contains(low, "devstral");
}

std::vector<std::string> parse_ollama_tags(const std::string& body) {
  std::vector<std::string> out;
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("models") || !j["models"].is_array()) return out;
  for (const auto& m : j["models"]) {
    if (m.is_object() && m.contains("name") && m["name"].is_string()) {
      auto name = m["name"].get<std::string>();
      if (!name.empty()) out.push_back(std::move(name));
    }
  }
  return out;
}

std::vector<std::string> parse_openai_models(const std::string& body) {
  std::vector<std::string> out;
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) return out;
  for (const auto& m : j["data"]) {
    if (m.is_object() && m.contains("id") && m["id"].is_string()) {
      auto id = m["id"].get<std::string>();
      if (!id.empty()) out.push_back(std::move(id));
    }
  }
  return out;
}

std::string normalize_ollama_host(std::string host) {
  host = std::string(core::trim(host));
  if (host.empty()) return "http://127.0.0.1:11434";
  if (!host.starts_with("http://") && !host.starts_with("https://")) host = "http://" + host;
  host = strip_trailing_slash(host);
  if (host.ends_with("/v1")) host.resize(host.size() - 3);
  return host;
}

std::string toml_quote(std::string_view v) {
  std::string out = "\"";
  for (char c : v) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') {
      out += "\\n";
      continue;
    }
    out += c;
  }
  return out + "\"";
}

// Inserts or updates a model price line under [prices] without disturbing existing entries.
std::string upsert_price(std::string_view toml_text, const std::string& model, const PresetTier& p) {
  if (model.empty() || (p.input_price <= 0.0 && p.output_price <= 0.0)) return std::string(toml_text);
  std::string entry = fmt::format("{} = {{ input = {:.4g}, output = {:.4g}{} }}", toml_quote(model), p.input_price, p.output_price,
                                  p.cache_read >= 0.0 ? fmt::format(", cache_read = {:.4g}", p.cache_read) : "");
  auto lines = core::split(toml_text, '\n', false);
  if (!lines.empty() && lines.back().empty()) lines.pop_back();
  std::size_t prices_start = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    auto t = core::trim(lines[i]);
    if (t.starts_with("[prices]") && !t.starts_with("[[")) {
      prices_start = i + 1;
      break;
    }
  }
  std::string key_prefix = toml_quote(model);
  if (prices_start == lines.size() && (lines.empty() || !core::trim(lines.back()).starts_with("[prices]"))) {
    if (!lines.empty() && !core::trim(lines.back()).empty()) lines.emplace_back("");
    lines.emplace_back("[prices]");
    lines.push_back(entry);
  } else {
    std::size_t end = prices_start;
    while (end < lines.size()) {
      auto t = core::trim(lines[end]);
      if (t.starts_with("[") && !t.starts_with("[[")) break;
      ++end;
    }
    for (std::size_t i = prices_start; i < end; ++i) {
      auto t = core::trim(lines[i]);
      if (t.starts_with(key_prefix) && t.find('=') != std::string_view::npos) {
        return std::string(toml_text);  // user already has a price for this model: keep it
      }
    }
    lines.insert(lines.begin() + static_cast<long>(prices_start), entry);
  }
  std::string out;
  for (const auto& l : lines) out += l + "\n";
  return out;
}

// The karkas server of a client's JSON config, null when it has none: under `top_key`, or one level down in "servers"
// (what `opencode mcp add` writes; OpenCode reads both). Comments are allowed (opencode.jsonc).
json json_karkas_entry(const fs::path& file, std::string_view top_key) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return nullptr;
  auto text = core::read_file(file);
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

// The program an entry starts: "command", or the first of its command array (OpenCode); "" when it names none.
std::string entry_command(const json& entry) {
  if (!entry.is_object() || !entry.contains("command")) return {};
  const auto& c = entry["command"];
  if (c.is_string()) return c.get<std::string>();
  return c.is_array() && !c.empty() && c[0].is_string() ? c[0].get<std::string>() : std::string();
}

bool toml_has_karkas_mcp(const fs::path& file) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return false;
  auto text = core::read_file(file);
  if (!text) return false;
  return core::contains(*text, "[mcp_servers.karkas]");
}

// The project a config file's karkas server serves ("" when it has none): the value after "--project" (or -C) in its
// args (or in its command array, OpenCode).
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

// The command of [mcp_servers.karkas] in Codex's TOML ("" when it has none), as merge_codex_toml_mcp writes it.
std::string toml_karkas_command(const fs::path& file) {
  auto text = core::read_file(file);
  if (!text) return {};
  bool in = false;
  for (const auto& line : core::split(*text, '\n')) {
    const auto t = core::trim(line);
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

// Claude Code's own registry (~/.claude.json): `claude mcp add` stores a server for the user ("mcpServers") or for one
// project ("projects" -> "<path>" -> "mcpServers").
bool claude_json_has_karkas(const fs::path& file, const fs::path& proj) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return false;
  auto text = core::read_file(file);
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

kk::VoidResult merge_json_mcp_entry(const fs::path& file, std::string_view top_key, const json& server_obj) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  json root = json::object();
  if (fs::is_regular_file(file, ec)) {
    auto text = core::read_file(file);
    if (!text) return std::unexpected(text.error());
    if (!core::trim(*text).empty()) {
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
  return core::write_file(file, root.dump(2) + "\n");
}

// Puts `command` in place of the program a JSON config's karkas entry starts; the rest of the file and its order stay.
kk::VoidResult replace_json_command(const fs::path& file, std::string_view top_key, const std::string& command) {
  auto text = core::read_file(file);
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
  return core::write_file(file, root.dump(2) + "\n");
}

kk::VoidResult merge_codex_toml_mcp(const fs::path& file, const std::string& karkas_bin, const fs::path& project_root,
                                    const std::string& client_id) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  std::string text;
  if (fs::is_regular_file(file, ec)) {
    auto r = core::read_file(file);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  // Remove existing [mcp_servers.karkas] section if present, then append cleanly.
  text = core::remove_config_section(text, "mcp_servers.karkas");
  while (text.size() >= 2 && text.ends_with("\n\n")) text.pop_back();
  if (!text.empty() && !text.ends_with('\n')) text += '\n';
  if (!text.empty()) text += '\n';
  text += "[mcp_servers.karkas]\n";
  text += "command = " + toml_quote(karkas_bin) + "\n";
  text += fmt::format("args = [\"--project\", {}, \"mcp\", \"--client\", {}]\n", toml_quote(project_root.string()),
                      toml_quote(client_id));
  return core::write_file(file, text);
}

// Takes the karkas server out of a client's JSON config: false when it has none, or when it serves another project
// (a global config). A file left with nothing but an empty server list goes, and so does an empty folder of the
// project it was in (.cursor, .vscode, ...).
kk::Result<bool> remove_json_mcp_entry(const fs::path& file, std::string_view top_key, const fs::path& root) {
  if (!json_has_karkas_server(file, top_key)) return false;
  if (auto served = json_karkas_project(file, top_key); !served.empty() && fs::path(served) != root) return false;
  auto text = core::read_file(file);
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
    if (auto r = core::write_file(file, j.dump(2) + "\n"); !r) return std::unexpected(r.error());
    return true;
  }
  std::error_code ec;
  fs::remove(file, ec);
  if (const auto dir = file.parent_path(); dir != root && dir.parent_path() == root && fs::is_empty(dir, ec)) fs::remove(dir, ec);
  return true;
}

// The hooks of Claude Code (docs/adr/0087, 0088), in the project's .claude/settings.json: next to .mcp.json, and not in
// settings.local.json, which the sessions Karkas starts for its agents read too.
struct ClaudeHook {
  const char* event;
  const char* matcher;
  std::string_view command;  // after the program
};
constexpr std::array<ClaudeHook, 3> kClaudeHooks = {{
    {"SessionStart", "startup|clear|compact", " now --hook"},  // where the work stands; not on resume: that chat has it
    {"Stop", "", " chat --stop-hook"},                         // the chat has grown: time for a new one
    {"PreToolUse", "Read", " chat --read-hook"},               // a whole big code file: in pieces
}};

fs::path claude_settings(const fs::path& root) { return root / ".claude" / "settings.json"; }

std::string hook_command(const std::string& cli, const ClaudeHook& h) { return "\"" + fs::path(cli).generic_string() + "\"" + std::string(h.command); }

bool is_our_hook(const nlohmann::ordered_json& h) {
  if (!h.is_object() || !h.contains("command") || !h["command"].is_string()) return false;
  const auto c = h["command"].get<std::string>();
  return core::contains(c, "karkas") && std::any_of(kClaudeHooks.begin(), kClaudeHooks.end(), [&](const auto& x) { return c.ends_with(x.command); });
}

// Changes the settings of the project's Claude Code; the order of the file and what is not touched stay. A file that gets
// empty goes. True when it changed.
kk::Result<bool> edit_claude_settings(const fs::path& root, const std::function<bool(nlohmann::ordered_json&)>& edit) {
  using ojson = nlohmann::ordered_json;
  const auto file = claude_settings(root);
  std::error_code ec;
  ojson j = ojson::object();
  if (fs::is_regular_file(file, ec)) {
    auto text = core::read_file(file);
    if (!text) return std::unexpected(text.error());
    if (!core::trim(*text).empty()) j = ojson::parse(*text, nullptr, false);
  }
  const ojson was = j;
  if (!j.is_object() || !edit(j)) return kk::fail("mcp", fmt::format("{} is not the plain JSON Karkas can change", file.string()));
  if (j == was) return false;
  if (j.empty()) {
    fs::remove(file, ec);
    if (fs::is_empty(file.parent_path(), ec)) fs::remove(file.parent_path(), ec);
    return true;
  }
  fs::create_directories(file.parent_path(), ec);
  if (auto r = core::write_file(file, j.dump(2) + "\n"); !r) return std::unexpected(r.error());
  return true;
}

// Writes the hooks with the program `cli`, "" takes them out.
kk::Result<bool> set_claude_hooks(const fs::path& root, const std::string& cli) {
  using ojson = nlohmann::ordered_json;
  return edit_claude_settings(root, [&](ojson& j) {
    if (j.contains("hooks") && !j["hooks"].is_object()) return false;
    for (const auto& h : kClaudeHooks) {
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
      if (cli.empty()) continue;
      ojson entry = ojson::object();
      if (*h.matcher != '\0') entry["matcher"] = h.matcher;
      entry["hooks"] = ojson::array({ojson{{"type", "command"}, {"command", hook_command(cli, h)}, {"timeout", 20}}});
      j["hooks"][h.event].push_back(entry);
    }
    return true;
  });
}

// The same for Codex's TOML ([mcp_servers.karkas]).
kk::Result<bool> remove_codex_toml_mcp(const fs::path& file, const fs::path& root) {
  if (!toml_has_karkas_mcp(file)) return false;
  auto text = core::read_file(file);
  if (!text) return std::unexpected(text.error());
  std::string rest = core::remove_config_section(*text, "mcp_servers.karkas");
  while (rest.size() >= 2 && rest.ends_with("\n\n")) rest.pop_back();
  if (!core::trim(rest).empty()) {
    if (auto r = core::write_file(file, rest); !r) return std::unexpected(r.error());
    return true;
  }
  std::error_code ec;
  fs::remove(file, ec);
  if (const auto dir = file.parent_path(); dir.parent_path() == root && fs::is_empty(dir, ec)) fs::remove(dir, ec);
  return true;
}

}  // namespace

const std::vector<ProviderPreset>& provider_presets() {
  static const std::vector<ProviderPreset> kPresets = {
      // Cloud providers
      {
          "deepseek",
          "DeepSeek",
          "openai_compat",
          "https://api.deepseek.com/v1",
          "DEEPSEEK_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"deepseek-reasoner", 0.55, 2.19, 0.14},
          {"deepseek-chat", 0.27, 1.10, 0.07},
          {"deepseek-chat", 0.27, 1.10, 0.07},
          {"deepseek-reasoner", "deepseek-chat"},
      },
      {
          "openai",
          "OpenAI",
          "openai_compat",
          "https://api.openai.com/v1",
          "OPENAI_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"gpt-5", 1.25, 10.0, 0.125},
          {"gpt-5-mini", 0.25, 2.0, 0.025},
          {"gpt-5-nano", 0.05, 0.40, 0.005},
          {"gpt-5", "gpt-5-mini", "gpt-5-nano", "o3", "o4-mini", "gpt-4.1", "gpt-4.1-mini"},
      },
      {
          "anthropic",
          "Anthropic (Claude)",
          "anthropic",
          "",
          "ANTHROPIC_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"claude-opus-5-5", 4.0, 20.0, 0.20},
          {"claude-sonnet-5-5", 2.0, 10.0, 0.10},
          {"claude-haiku-5-5", 0.10, 0.50, -1.0},
          {"claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5", "claude-fable-5-1"},
      },
      {
          "gemini",
          "Google Gemini",
          "openai_compat",
          "https://generativelanguage.googleapis.com/v1beta/openai",
          "GEMINI_API_KEY",
          {"GOOGLE_API_KEY"},
          false,
          "",
          "",
          "",
          {"gemini-2.5-pro", 1.25, 10.0, 0.31},
          {"gemini-2.5-flash", 0.15, 0.60, 0.0375},
          {"gemini-2.5-flash-lite", 0.075, 0.30, -1.0},
          {"gemini-2.5-pro", "gemini-2.5-flash", "gemini-2.5-flash-lite"},
      },
      {
          "openrouter",
          "OpenRouter",
          "openai_compat",
          "https://openrouter.ai/api/v1",
          "OPENROUTER_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"anthropic/claude-sonnet-4", 3.0, 15.0, -1.0},
          {"deepseek/deepseek-chat-v3-0324", 0.30, 0.88, -1.0},
          {"google/gemini-2.5-flash", 0.15, 0.60, -1.0},
          {"anthropic/claude-sonnet-4", "openai/gpt-5", "deepseek/deepseek-chat-v3-0324", "google/gemini-2.5-pro",
           "google/gemini-2.5-flash", "qwen/qwen3-coder"},
      },
      {
          "groq",
          "Groq",
          "openai_compat",
          "https://api.groq.com/openai/v1",
          "GROQ_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"llama-3.3-70b-versatile", 0.59, 0.79, -1.0},
          {"qwen-qwq-32b", 0.29, 0.39, -1.0},
          {"llama-3.1-8b-instant", 0.05, 0.08, -1.0},
          {"llama-3.3-70b-versatile", "qwen-qwq-32b", "llama-3.1-8b-instant"},
      },
      {
          "mistral",
          "Mistral",
          "openai_compat",
          "https://api.mistral.ai/v1",
          "MISTRAL_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"mistral-large-latest", 2.0, 6.0, -1.0},
          {"codestral-latest", 0.30, 0.90, -1.0},
          {"mistral-small-latest", 0.10, 0.30, -1.0},
          {"mistral-large-latest", "codestral-latest", "devstral-small-latest", "mistral-small-latest"},
      },
      {
          "xai",
          "xAI (Grok)",
          "openai_compat",
          "https://api.x.ai/v1",
          "XAI_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"grok-3", 3.0, 15.0, -1.0},
          {"grok-3-mini", 0.30, 0.50, -1.0},
          {"grok-3-mini", 0.30, 0.50, -1.0},
          {"grok-3", "grok-3-mini"},
      },
      // Local servers (free, no key required)
      {
          "ollama",
          "Ollama (local)",
          "openai_compat",
          "http://127.0.0.1:11434/v1",
          "",
          {},
          true,
          "http://127.0.0.1:11434/api/tags",
          "ollama",
          "ollama",
          {"qwen3-coder", 0, 0, -1},
          {"qwen3-coder", 0, 0, -1},
          {"qwen3-coder", 0, 0, -1},
          {"qwen3-coder", "qwen2.5-coder:14b", "deepseek-r1:14b", "llama3.3"},
      },
      {
          "lmstudio",
          "LM Studio (local)",
          "openai_compat",
          "http://127.0.0.1:1234/v1",
          "",
          {},
          true,
          "http://127.0.0.1:1234/v1/models",
          "openai",
          "lms",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
      {
          "llamacpp",
          "llama.cpp server (local)",
          "openai_compat",
          "http://127.0.0.1:8080/v1",
          "",
          {},
          true,
          "http://127.0.0.1:8080/v1/models",
          "openai",
          "llama-server",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
      {
          "vllm",
          "vLLM (local)",
          "openai_compat",
          "http://127.0.0.1:8000/v1",
          "",
          {},
          true,
          "http://127.0.0.1:8000/v1/models",
          "openai",
          "vllm",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
      {
          "jan",
          "Jan (local)",
          "openai_compat",
          "http://127.0.0.1:1337/v1",
          "",
          {},
          true,
          "http://127.0.0.1:1337/v1/models",
          "openai",
          "",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
  };
  return kPresets;
}

const ProviderPreset* find_provider_preset(std::string_view id) {
  for (const auto& p : provider_presets()) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

const std::vector<McpClientKind>& mcp_client_kinds() {
  static const std::vector<McpClientKind> kKinds = {
      {"agy", "Antigravity"}, {"cursor", "Cursor"},     {"vscode", "VS Code"},    {"codex", "Codex CLI"},
      {"gemini", "Gemini CLI"}, {"claude", "Claude Code"}, {"windsurf", "Windsurf"}, {"opencode", "OpenCode"},
      {"qwen", "Qwen Code"},  {"goose", "Goose"},       {"generic", "Any MCP client"},
  };
  return kKinds;
}

std::string mcp_client_name(std::string_view id) {
  for (const auto& k : mcp_client_kinds()) {
    if (k.id == id) return k.name;
  }
  return std::string(id);
}

std::string mcp_client_from_info(std::string_view client_info_name) {
  const auto low = core::to_lower(std::string(client_info_name));
  // Most specific first: Cursor reports "cursor-vscode", Qwen Code is a fork of Gemini CLI.
  static const std::array<std::pair<const char*, const char*>, 13> kWords = {{{"cursor", "cursor"},
                                                                              {"windsurf", "windsurf"},
                                                                              {"cascade", "windsurf"},
                                                                              {"antigravity", "agy"},
                                                                              {"jetski", "agy"},
                                                                              {"qwen", "qwen"},
                                                                              {"gemini", "gemini"},
                                                                              {"codex", "codex"},
                                                                              {"claude", "claude"},
                                                                              {"opencode", "opencode"},
                                                                              {"goose", "goose"},
                                                                              {"visual studio code", "vscode"},
                                                                              {"vscode", "vscode"}}};
  for (const auto& [word, id] : kWords) {
    if (core::contains(low, word)) return id;
  }
  return {};
}

std::string mcp_tier_model(const core::ModelTier& tier) {
  if (!tier.is_mcp()) return tier.model;
  if (tier.model.empty()) return {};
  // Display names written as the model by earlier versions (ADR 0055) are not models.
  static const std::set<std::string, std::less<>> kLegacy = {"MCP client", "OpenAI Codex CLI", "VS Code (MCP / Copilot)",
                                                             "Any MCP client (.mcp.json)", "mcp"};
  if (kLegacy.contains(tier.model)) return {};
  for (const auto& k : mcp_client_kinds()) {
    if (k.name == tier.model) return {};
  }
  return tier.model;
}

std::string tier_display_model(const core::ModelTier& tier) {
  if (!tier.is_mcp()) return tier.model;
  if (auto m = mcp_tier_model(tier); !m.empty()) return m;
  return tier.mcp_client.empty() ? std::string("MCP client") : mcp_client_name(tier.mcp_client);
}

bool is_local_url(std::string_view base_url) {
  if (base_url.empty()) return false;
  auto low = core::to_lower(std::string(base_url));
  auto scheme = low.find("://");
  std::string_view host = scheme == std::string::npos ? std::string_view(low) : std::string_view(low).substr(scheme + 3);
  auto slash = host.find('/');
  if (slash != std::string_view::npos) host = host.substr(0, slash);
  // Strip port (handle [::1]:port).
  if (host.starts_with("[")) {
    auto close = host.find(']');
    if (close != std::string_view::npos) host = host.substr(1, close - 1);
  } else if (auto colon = host.find(':'); colon != std::string_view::npos) {
    host = host.substr(0, colon);
  }
  return host == "localhost" || host == "127.0.0.1" || host == "::1" || host == "0.0.0.0" || host.ends_with(".local");
}

TierPick pick_local_tiers(const std::vector<std::string>& models, const std::string& fallback) {
  std::vector<std::string> chat;
  for (const auto& m : models) {
    if (!is_embedding_model(m)) chat.push_back(m);
  }
  if (chat.empty()) chat = models;
  if (chat.empty()) return {fallback, fallback, fallback};
  // Sort a copy by preference: coding models and larger parameter counts toward the front.
  std::vector<std::string> ranked = chat;
  std::stable_sort(ranked.begin(), ranked.end(), [](const std::string& a, const std::string& b) {
    int sa = model_param_score(a);
    int sb = model_param_score(b);
    bool ca = is_coder_model(a);
    bool cb = is_coder_model(b);
    if (ca != cb) return ca;
    if (sa != sb) return sa > sb;
    return false;
  });
  TierPick pick;
  pick.strong = ranked.front();
  pick.medium = ranked.size() > 1 ? ranked[ranked.size() / 2] : ranked.front();
  pick.cheap = ranked.back();
  return pick;
}

kk::Result<std::vector<std::string>> fetch_models(std::string_view base_url, std::string_view api_key_env,
                                                  IHttpTransport& http, int timeout_ms,
                                                  const std::function<std::optional<std::string>(std::string_view)>& get_env) {
  if (base_url.empty()) return kk::fail("http", "empty base_url");
  std::string base = strip_trailing_slash(std::string(base_url));
  bool looks_ollama = core::contains(base, ":11434");
  std::vector<std::pair<std::string, std::string>> headers;
  if (!api_key_env.empty()) {
    std::optional<std::string> key;
    if (get_env) {
      key = get_env(api_key_env);
    } else if (const char* v = std::getenv(std::string(api_key_env).c_str()); v != nullptr && *v != '\0') {
      key = v;
    }
    if (key && !key->empty()) headers.emplace_back("authorization", "Bearer " + *key);
  }

  // Try Ollama /api/tags first when hitting port 11434.
  if (looks_ollama) {
    std::string root = base.ends_with("/v1") ? base.substr(0, base.size() - 3) : base;
    HttpRequest req;
    req.url = root + "/api/tags";
    req.timeout_ms = timeout_ms;
    req.headers = headers;
    auto r = http.get(req);
    if (r && r->status == 200) return parse_ollama_tags(r->body);
  }

  // OpenAI-compatible GET /models (base_url usually already ends with /v1).
  HttpRequest req;
  req.url = base + "/models";
  req.timeout_ms = timeout_ms;
  req.headers = headers;
  auto r = http.get(req);
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("http", fmt::format("HTTP {} from {}", r->status, req.url));
  return parse_openai_models(r->body);
}

const DiscoveredApi* DiscoveryResult::best_api() const {
  // Prefer a ready cloud provider first (user explicitly configured an API key), then a running local server.
  for (const auto& a : apis) {
    if (a.ready && !a.local) return &a;
  }
  for (const auto& a : apis) {
    if (a.ready && a.local) return &a;
  }
  return nullptr;
}

const DiscoveredApi* DiscoveryResult::find_api(std::string_view preset_id) const {
  for (const auto& a : apis) {
    if (a.preset_id == preset_id) return &a;
  }
  return nullptr;
}

const DiscoveredClient* DiscoveryResult::find_client(std::string_view client_id) const {
  for (const auto& c : clients) {
    if (c.id == client_id) return &c;
  }
  return nullptr;
}

bool DiscoveryResult::has_claude_code() const {
  const auto* c = find_client("claude");
  return c != nullptr && c->found;
}

bool DiscoveryResult::any_ready() const {
  if (best_api() != nullptr) return true;
  for (const auto& c : clients) {
    if (c.found && c.id != "generic") return true;
  }
  return false;
}

std::vector<DiscoveredClient> discover_clients(const DiscoverOptions& opts) {
  struct {
    std::vector<DiscoveredClient> clients;
  } res;
  const fs::path home = home_of(opts);
  const fs::path cfg_home = config_home_of(opts);
  std::error_code ec;
  const fs::path proj = opts.project_root.empty() ? fs::path() : core::normalize(opts.project_root);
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
          auto text = core::read_file(user);
          // A Windows path has its backslashes doubled in a TOML string.
          const auto quoted = toml_quote(proj.string());
          c.connected = toml_has_karkas_mcp(user) && text &&
                        (proj.empty() || !core::contains(*text, "--project") || core::contains(*text, proj.string()) ||
                         core::contains(*text, quoted.substr(1, quoted.size() - 2)));
          if (c.connected) entry_runs(user, toml_karkas_command(user));
        }
      } else if (json_top_key.empty()) {
        // Goose's YAML: an extension that runs karkas for this project.
        auto text = core::read_file(c.config_path);
        c.connected = text && core::contains(*text, "karkas") && (proj.empty() || core::contains(*text, proj.string()));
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

DiscoveryResult discover(const DiscoverOptions& opts) {
  DiscoveryResult res;
  std::unique_ptr<CurlTransport> owned_http;
  IHttpTransport* http = opts.http;
  if (opts.probe_local && http == nullptr) {
    owned_http = std::make_unique<CurlTransport>();
    http = owned_http.get();
  }
  const fs::path home = home_of(opts);
  const fs::path cfg_home = config_home_of(opts);
  std::error_code ec;

  // 1. API providers (cloud env vars + local servers).
  for (const auto& p : provider_presets()) {
    DiscoveredApi d;
    d.preset_id = p.id;
    d.name = p.name;
    d.provider = p.provider;
    d.base_url = p.base_url;
    d.api_key_env = p.api_key_env;
    d.local = p.local;
    d.default_strong = p.strong.model;
    d.default_medium = p.medium.model;
    d.default_cheap = p.cheap.model;
    d.models = p.suggested_models;

    if (!p.local) {
      std::string matched_env;
      if (env_get(opts, p.api_key_env)) {
        matched_env = p.api_key_env;
      } else {
        for (const auto& alt : p.alt_key_envs) {
          if (env_get(opts, alt)) {
            matched_env = alt;
            break;
          }
        }
      }
      if (!matched_env.empty()) {
        d.api_key_env = matched_env;
        d.ready = true;
        d.installed = true;
        d.status = matched_env + " is set";
      } else {
        d.status = p.api_key_env + " not set";
      }
      res.apis.push_back(std::move(d));
      continue;
    }

    // Local server.
    std::string probe_url = p.probe_url;
    if (p.id == "ollama") {
      if (auto oh = env_get(opts, "OLLAMA_HOST")) {
        auto norm = normalize_ollama_host(*oh);
        d.base_url = norm + "/v1";
        probe_url = norm + "/api/tags";
      }
    }
    bool bin_found = !p.binary.empty() && !exe_find(opts, p.binary).empty();
    bool dir_found = false;
    if (p.id == "ollama") dir_found = fs::is_directory(home / ".ollama", ec);
    if (p.id == "lmstudio") {
      dir_found = fs::is_directory(home / ".lmstudio", ec) || fs::is_directory(home / ".cache" / "lm-studio", ec);
    }
    if (p.id == "jan") dir_found = fs::is_directory(home / "jan", ec) || fs::is_directory(cfg_home / "Jan", ec);
    d.installed = bin_found || dir_found;

    if (opts.probe_local && http != nullptr && !probe_url.empty()) {
      HttpRequest req;
      req.url = probe_url;
      req.timeout_ms = opts.probe_timeout_ms;
      auto r = http->get(req);
      if (r && r->status == 200) {
        auto live = p.probe_kind == "ollama" ? parse_ollama_tags(r->body) : parse_openai_models(r->body);
        d.ready = true;
        d.installed = true;
        if (!live.empty()) {
          d.models = live;
          auto pick = pick_local_tiers(live, p.strong.model);
          d.default_strong = pick.strong;
          d.default_medium = pick.medium;
          d.default_cheap = pick.cheap;
          d.status = fmt::format("running ({} model{})", live.size(), live.size() == 1 ? "" : "s");
        } else {
          d.status = "running (no models loaded yet)";
        }
      }
    }
    if (!d.ready) {
      d.status = d.installed ? "installed (server not running)" : "not running";
    }
    res.apis.push_back(std::move(d));
  }

  // Sort APIs: ready first (cloud keys, then running local), then installed local, then others.
  std::stable_sort(res.apis.begin(), res.apis.end(), [](const DiscoveredApi& a, const DiscoveredApi& b) {
    auto rank = [](const DiscoveredApi& x) {
      if (x.ready && !x.local) return 0;
      if (x.ready && x.local) return 1;
      if (x.installed) return 2;
      return 3;
    };
    return rank(a) < rank(b);
  });

  // 2. MCP clients.
  res.clients = discover_clients(opts);

  return res;
}

std::optional<DiscoveredApi> api_from_preset(std::string_view preset_id) {
  const auto* p = find_provider_preset(preset_id);
  if (p == nullptr) return std::nullopt;
  DiscoveredApi d;
  d.preset_id = p->id;
  d.name = p->name;
  d.provider = p->provider;
  d.base_url = p->base_url;
  d.api_key_env = p->api_key_env;
  d.local = p->local;
  d.default_strong = p->strong.model;
  d.default_medium = p->medium.model;
  d.default_cheap = p->cheap.model;
  d.models = p->suggested_models;
  return d;
}

kk::Result<std::string> apply_api_preset(const fs::path& project_root, const DiscoveredApi& api, const std::string& strong_model,
                                         const std::string& medium_model, const std::string& cheap_model) {
  std::string m_strong = !strong_model.empty() ? strong_model : api.default_strong;
  std::string m_medium = !medium_model.empty() ? medium_model : (!api.default_medium.empty() ? api.default_medium : m_strong);
  std::string m_cheap = !cheap_model.empty() ? cheap_model : (!api.default_cheap.empty() ? api.default_cheap : m_medium);
  if (m_strong.empty()) return kk::fail("config", fmt::format("preset '{}' has no model name; specify a model", api.preset_id));

  fs::path toml_path = project_root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = core::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }

  auto set_val = [&](std::string_view sec, std::string_view key, const std::optional<std::string>& val) -> kk::VoidResult {
    auto r = core::set_config_value(text, sec, key, val);
    if (!r) return std::unexpected(r.error());
    text = std::move(*r);
    return {};
  };

  auto opt_nonempty = [](const std::string& s) -> std::optional<std::string> {
    return s.empty() ? std::nullopt : std::optional<std::string>(s);
  };

  const std::array<std::pair<const char*, std::string>, 3> tiers = {{{"models.strong", m_strong}, {"models.medium", m_medium}, {"models.cheap", m_cheap}}};
  for (const auto& [sec, model] : tiers) {
    if (auto r = set_val(sec, "provider", api.provider); !r) return std::unexpected(r.error());
    if (auto r = set_val(sec, "model", model); !r) return std::unexpected(r.error());
    if (auto r = set_val(sec, "base_url", opt_nonempty(api.base_url)); !r) return std::unexpected(r.error());
    // Store api_key_env when non-empty and different from provider default (or explicit for clarity on openai_compat).
    std::string def_env = api.provider == "openai_compat" ? "OPENAI_API_KEY" : "ANTHROPIC_API_KEY";
    std::optional<std::string> env_opt =
        (!api.api_key_env.empty() && api.api_key_env != def_env) ? std::optional<std::string>(api.api_key_env) : std::nullopt;
    if (auto r = set_val(sec, "api_key_env", env_opt); !r) return std::unexpected(r.error());
  }

  // Write known prices for cloud presets so `karkas cost` and `metrics::check_price` work immediately.
  if (const auto* preset = find_provider_preset(api.preset_id); preset != nullptr && !preset->local) {
    std::set<std::string> added;
    for (const auto& pt : {preset->strong, preset->medium, preset->cheap}) {
      if (!pt.model.empty() && added.insert(pt.model).second) {
        text = upsert_price(text, pt.model, pt);
      }
    }
  }

  if (auto r = set_val("agents", "mode", std::string("api")); !r) return std::unexpected(r.error());

  core::Config probe;
  if (auto r = core::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = core::write_file(toml_path, text); !r) return std::unexpected(r.error());
  return fmt::format("configured {} ({} / {} / {}) in {}", api.name, m_strong, m_medium, m_cheap, toml_path.string());
}

kk::Result<std::string> add_api_tier(const fs::path& project_root, const std::string& tier_name, const DiscoveredApi& api,
                                     const std::string& model) {
  if (tier_name.empty()) return kk::fail("config", "tier name is required");
  std::string mdl = !model.empty() ? model : api.default_strong;
  if (mdl.empty()) return kk::fail("config", fmt::format("preset '{}' has no model name; specify a model", api.preset_id));

  fs::path toml_path = project_root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = core::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  auto set_val = [&](std::string_view sec, std::string_view key, const std::optional<std::string>& val) -> kk::VoidResult {
    auto r = core::set_config_value(text, sec, key, val);
    if (!r) return std::unexpected(r.error());
    text = std::move(*r);
    return {};
  };
  auto opt_nonempty = [](const std::string& s) -> std::optional<std::string> {
    return s.empty() ? std::nullopt : std::optional<std::string>(s);
  };
  std::string sec = "models." + tier_name;
  if (auto r = set_val(sec, "provider", api.provider); !r) return std::unexpected(r.error());
  if (auto r = set_val(sec, "model", mdl); !r) return std::unexpected(r.error());
  if (auto r = set_val(sec, "base_url", opt_nonempty(api.base_url)); !r) return std::unexpected(r.error());
  std::string def_env = api.provider == "openai_compat" ? "OPENAI_API_KEY" : "ANTHROPIC_API_KEY";
  std::optional<std::string> env_opt =
      (!api.api_key_env.empty() && api.api_key_env != def_env) ? std::optional<std::string>(api.api_key_env) : std::nullopt;
  if (auto r = set_val(sec, "api_key_env", env_opt); !r) return std::unexpected(r.error());
  if (auto r = set_val(sec, "client", std::nullopt); !r) return std::unexpected(r.error());

  if (const auto* preset = find_provider_preset(api.preset_id); preset != nullptr && !preset->local) {
    for (const auto& pt : {preset->strong, preset->medium, preset->cheap}) {
      if (pt.model == mdl) {
        text = upsert_price(text, pt.model, pt);
        break;
      }
    }
  }
  core::Config probe;
  if (auto r = core::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = core::write_file(toml_path, text); !r) return std::unexpected(r.error());
  return fmt::format("added [models.{}] ({}: {}) in {}", tier_name, api.name, mdl, toml_path.string());
}

std::string generic_mcp_snippet(const fs::path& project_root, const std::function<std::string(const std::string&)>& find_exe) {
  std::string kbin = karkas_cli_path(find_exe);
  json j = {{"mcpServers", {{"karkas", {{"command", kbin}, {"args", {"--project", project_root.string(), "mcp"}}}}}}};
  return j.dump(2) + "\n";
}

kk::Result<McpConnectResult> connect_mcp_client(const fs::path& project_root, std::string_view client_id, const DiscoverOptions& env,
                                                bool switch_mode) {
  if (project_root.empty()) return kk::fail("mcp", "no project directory specified");
  const fs::path root = core::normalize(project_root);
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

  auto merge = [&](const fs::path& file, std::string_view key, const json& entry) -> kk::VoidResult {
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
    return kk::fail("mcp", fmt::format("unknown MCP client '{}' (supported: {})", id, core::join(ids, ", ")));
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
                     "file is read in pieces";
    } else {
      out.next_step += fmt::format("\nThe hook that tells a new chat where the work stands was not written ({}): add a SessionStart hook "
                                   "with the command {}",
                                   h.error().message, hook_command(kbin, kClaudeHooks[0]));
    }
  }

  // A selectable MCP tier [models.mcp_<client>] for any level, block or role (ADR 0055). Its model stays the user's:
  // an MCP tier needs none (the client runs its own), so a model set by hand is kept.
  out.tier_name = "mcp_" + id;
  std::string sec = "models." + out.tier_name;
  if (auto r = core::write_config_value(root, sec, "provider", std::string("mcp")); !r) return std::unexpected(r.error());
  if (auto r = core::write_config_value(root, sec, "client", id); !r) return std::unexpected(r.error());

  if (switch_mode) {
    if (auto r = core::write_config_value(root, "agents", "mode", std::string("mcp")); !r) return std::unexpected(r.error());
    if (auto r = core::write_config_value(root, "agents", "client", std::string(id == "claude" ? "claude" : "any")); !r) {
      return std::unexpected(r.error());
    }
  }
  return out;
}

namespace {

// The roles, levels and blocks of both modes that name one of `tiers` leave `text` (they go back to their defaults);
// `unpinned` gets each as "<section>.<key>", `escalations` the routings that still name one.
kk::VoidResult unpin_tiers(std::string& text, const core::Config& was, const std::set<std::string>& tiers, std::vector<std::string>& unpinned,
                           std::vector<std::string>& escalations) {
  auto unpin = [&](const std::string& sec, const std::string& key) -> kk::VoidResult {
    auto r = core::set_config_value(text, sec, key, std::nullopt);
    if (!r) return std::unexpected(r.error());
    if (*r == text) return {};  // a default, not written in the file: nothing to take back
    text = std::move(*r);
    unpinned.push_back(sec + "." + key);
    return {};
  };
  for (const auto& [prefix, maps] : {std::pair<std::string, const core::ModelMaps*>{"", &was.api_maps}, {"mcp.", &was.mcp_maps}}) {
    for (const auto& [role, tier] : maps->roles) {
      if (!tiers.contains(tier)) continue;
      if (auto r = unpin(prefix + "roles", role); !r) return r;
    }
    for (const auto& [level, tier] : maps->levels) {
      if (!tiers.contains(tier)) continue;
      if (auto r = unpin(prefix + "levels", std::to_string(level)); !r) return r;
    }
    for (const auto& [block, tier] : maps->block_tiers) {
      if (!tiers.contains(tier)) continue;
      if (auto r = unpin(prefix + "blocks", block); !r) return r;
    }
    if (std::any_of(maps->escalate.begin(), maps->escalate.end(), [&](const std::string& t) { return tiers.contains(t); })) {
      escalations.push_back("[" + prefix + "routing] escalate");
    }
  }
  return {};
}

// "api.deepseek.com" of "https://api.deepseek.com/v1".
std::string url_host(std::string_view url) {
  if (auto p = url.find("://"); p != std::string_view::npos) url.remove_prefix(p + 3);
  url = url.substr(0, url.find('/'));
  return core::to_lower(std::string(url));
}

}  // namespace

kk::Result<ApiDisconnectResult> disconnect_api(const fs::path& project_root, const DiscoveredApi& api) {
  if (project_root.empty()) return kk::fail("config", "no project directory specified");
  const fs::path toml_path = core::normalize(project_root) / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = core::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  core::Config was;
  if (auto r = core::apply_config_text(was, text, toml_path.string()); !r) return std::unexpected(r.error());
  // Its tiers: the same provider at the same server (the same rule karkas-gui shows "connected" by).
  std::set<std::string> tiers;
  for (const auto& [name, t] : was.models) {
    if (t.provider != api.provider) continue;
    const bool same = api.provider == "anthropic" ? t.base_url.empty() : url_host(t.base_url) == url_host(api.base_url);
    if (same) tiers.insert(name);
  }
  if (tiers.empty()) return kk::fail("config", fmt::format("{} is not connected to this project", api.name));
  ApiDisconnectResult out;
  out.tiers.assign(tiers.begin(), tiers.end());
  std::vector<std::string> escalations;
  if (auto r = unpin_tiers(text, was, tiers, out.unpinned, escalations); !r) return std::unexpected(r.error());
  for (const auto& t : tiers) text = core::remove_config_section(text, "models." + t);
  core::Config probe;
  if (auto r = core::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = core::write_file(toml_path, text); !r) return std::unexpected(r.error());
  std::vector<std::string> sections;
  for (const auto& t : out.tiers) sections.push_back("[models." + t + "]");
  out.summary = fmt::format("Disconnected {}: removed {}", api.name, core::join(sections, ", "));
  if (!out.unpinned.empty()) out.summary += fmt::format("; back to their defaults: {}", core::join(out.unpinned, ", "));
  if (!escalations.empty()) out.next_step = fmt::format("Take {} out of {} in karkas.toml.", core::join(out.tiers, ", "), core::join(escalations, ", "));
  return out;
}

kk::Result<McpDisconnectResult> disconnect_mcp_client(const fs::path& project_root, std::string_view client_id,
                                                      const DiscoverOptions& env) {
  if (project_root.empty()) return kk::fail("mcp", "no project directory specified");
  const fs::path root = core::normalize(project_root);
  const fs::path home = home_of(env);
  const std::string id(client_id);
  const auto& kinds = mcp_client_kinds();
  if (std::none_of(kinds.begin(), kinds.end(), [&](const auto& k) { return k.id == id; })) {
    std::vector<std::string> ids;
    for (const auto& k : kinds) ids.push_back(k.id);
    return kk::fail("mcp", fmt::format("unknown MCP client '{}' (supported: {})", id, core::join(ids, ", ")));
  }
  McpDisconnectResult out;
  out.tier_name = "mcp_" + id;

  // karkas.toml first, checked before any file changes: the tier, the pins that name it, launch and client.
  const fs::path toml_path = root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = core::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  core::Config was;
  if (auto r = core::apply_config_text(was, text, toml_path.string()); !r) return std::unexpected(r.error());
  auto erase = [&](const std::string& sec, const std::string& key) -> kk::VoidResult {
    auto r = core::set_config_value(text, sec, key, std::nullopt);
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
    if (auto r = core::set_config_value(text, "agents", "client", std::string("any")); r) {
      text = std::move(*r);
    } else {
      return std::unexpected(r.error());
    }
  }
  text = core::remove_config_section(text, "models." + out.tier_name);
  core::Config probe;
  if (auto r = core::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());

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
    if (auto r = core::write_file(toml_path, text); !r) return std::unexpected(r.error());
  }

  const std::string name = mcp_client_name(id);
  out.summary = out.config_file.empty() ? fmt::format("Removed [models.{}]", out.tier_name)
                                        : fmt::format("Removed the karkas MCP server of {} from {} and [models.{}]", name,
                                                      out.config_file.string(), out.tier_name);
  if (!out.unpinned.empty()) out.summary += fmt::format("; back to their defaults: {}", core::join(out.unpinned, ", "));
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
    out.next_step += fmt::format("Take {} out of {} in karkas.toml.", out.tier_name, core::join(escalations, ", "));
  }
  return out;
}

std::vector<std::string> launch_clients(const core::Config& cfg, const DiscoverOptions& opts) {
  std::vector<std::string> out;
  auto add = [&](const std::string& id) {
    if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
  };
  const auto clients = discover_clients(opts);
  // The clients of the project: connected (their own config names karkas for this project) and installed.
  bool connected_other = false;
  bool connected_claude = false;
  for (const auto& c : clients) {
    if (!c.connected) continue;
    if (c.id == "claude") {
      connected_claude = true;
    } else if (c.id != "generic") {
      connected_other = true;
    }
  }
  auto has_tier = [&](std::string_view id) {
    return std::any_of(cfg.models.begin(), cfg.models.end(),
                       [&](const auto& kv) { return kv.second.is_mcp() && kv.second.bound_client() == id; });
  };
  // Claude Code gets an MCP config of its own: it needs no registration. It starts where it is the project's client
  // (connected, chosen, a tier bound to it) or where no other client is: not next to the user's Cursor (ADR 0075).
  const bool claude_tier = has_tier("claude");
  const bool claude_installed = !exe_find(opts, cfg.mcp_launch_command.empty() ? "claude" : cfg.mcp_launch_command).empty();
  const bool claude_ready =
      claude_installed && (connected_claude || cfg.mcp_claude_only() || claude_tier || !connected_other || opts.project_root.empty());

  if (cfg.mcp_claude_only() && claude_ready) add("claude");
  // First the MCP AIs explicitly in [models.*] of this project, then other connected clients, then Claude Code.
  for (int pass = 0; pass < 2; ++pass) {
    for (const auto& c : clients) {
      if (!c.connected || c.id == "claude" || !c.can_launch || c.binary.empty()) continue;
      if ((pass == 0) == has_tier(c.id)) add(c.id);
    }
    if ((pass == 0) == (claude_tier || connected_claude) && claude_ready) add("claude");
  }
  return out;
}

std::vector<McpRepair> repair_mcp_entries(const fs::path& project_root, const DiscoverOptions& env) {
  std::vector<McpRepair> out;
  if (project_root.empty()) return out;
  DiscoverOptions opts = env;
  opts.project_root = core::normalize(project_root);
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
      auto text = core::read_file(claude_settings(opts.project_root));
      if (text && core::contains(*text, kClaudeHooks[0].command)) (void)set_claude_hooks(opts.project_root, cli);
    }
    out.push_back(std::move(r));
  }
  return out;
}

namespace {

// "Gemini Neon (High)", "gemini-4-neon-high" -> "gemini-neon"; "Claude Opus 5.5 (High)" -> "claude-opus-5-5".
std::string plain_model(std::string_view model) {
  std::string m = core::to_lower(core::trim(model));
  if (const auto at = m.rfind(" ("); at != std::string::npos && m.ends_with(')')) m.resize(at);
  std::ranges::replace_if(m, [](char c) { return c == ' ' || c == '.'; }, '-');
  for (std::string_view effort : {"-none", "-minimal", "-low", "-medium", "-high", "-xhigh", "-max"}) {
    if (m.ends_with(effort)) {
      m.resize(m.size() - effort.size());
      break;
    }
  }
  if (constexpr std::string_view kFour = "gemini-4-"; m.starts_with(kFour)) m = "gemini-" + m.substr(kFour.size());
  return m;
}

}  // namespace

std::optional<core::Price> list_price(std::string_view model) {
  const auto name = plain_model(model);
  if (name.empty()) return std::nullopt;
  auto price = [](double in, double out, double read) {
    core::Price p;
    p.input = in;
    p.output = out;
    p.cache_read = read;
    return p;
  };
  // The models Antigravity runs: ai.google.dev/gemini-api/docs/pricing, the standard tier, read on 2026-12-19. (From
  // 2027-01-12 Google also bills cache writes of Gemini 4, at 1.25x the input price: Antigravity does not report them.)
  static const std::map<std::string, core::Price> kGemini = {
      {"gemini-carbon", price(4.0, 20.0, 0.20)},
      {"gemini-neon", price(3.0, 15.0, 0.15)},
      {"gemini-helium", price(1.5, 7.5, 0.075)},
      {"gemini-hydrogen", price(1.5, 7.5, 0.075)},
  };
  if (auto it = kGemini.find(name); it != kGemini.end()) return it->second;
  for (const auto& preset : provider_presets()) {
    for (const auto* t : {&preset.strong, &preset.medium, &preset.cheap}) {
      if (t->input_price > 0 && plain_model(t->model) == name) return price(t->input_price, t->output_price, t->cache_read);
    }
  }
  return std::nullopt;
}

std::string client_model(std::string_view client, const DiscoverOptions& opts) {
  if (client == "codex") {  // ~/.codex/config.toml, above its first table
    auto toml = core::read_file(home_of(opts) / ".codex" / "config.toml");
    if (!toml) return {};
    static const std::regex named(R"re(^\s*model\s*=\s*["']([^"']+)["'])re");
    for (const auto& line : core::split(*toml, '\n')) {
      if (core::trim(line).starts_with('[')) break;
      if (std::smatch m; std::regex_search(line, m, named)) return m[1].str();
    }
    return {};
  }
  if (client != "agy") return {};
  auto text = core::read_file(home_of(opts) / ".gemini" / "antigravity-cli" / "settings.json");
  if (!text) return {};
  auto j = json::parse(*text, nullptr, false, true);
  return j.is_object() && j.contains("model") && j["model"].is_string() ? j["model"].get<std::string>() : std::string();
}

std::string find_client_program(const std::string& name, const DiscoverOptions& opts) { return exe_find(opts, name); }

std::string launch_client_for(std::string_view turn_client, const std::vector<std::string>& ready) {
  if (turn_client.empty()) return ready.empty() ? std::string() : ready.front();
  return std::find(ready.begin(), ready.end(), turn_client) != ready.end() ? std::string(turn_client) : std::string();
}

std::string resolve_launch(const core::Config& cfg, const DiscoverOptions& opts) {
  if (cfg.mcp_launch != "auto") return cfg.mcp_launch;
  if (env_get(opts, kServedByClient)) return {};
  return launch_clients(cfg, opts).empty() ? std::string() : std::string("auto");
}

AiHealth check_ai_health(const core::Config& cfg, const DiscoverOptions& opts) {
  AiHealth h;
  // Mode mcp with client "any": any MCP client answers every turn, the tiers are only hints (ADR 0055).
  const bool tiers_are_hints = cfg.mcp() && !cfg.mcp_claude_only();
  if (!cfg.mcp() && cfg.models.empty()) {
    h.state = AiHealth::State::NoModels;
    h.summary = "AI not configured";
    h.detail = "No [models.*] tiers in karkas.toml. Connect an API or MCP client in Project -> AI.";
    h.issues = {h.detail};
    return h;
  }

  // The tiers the agents will use and where: [roles] (a worker on "auto" goes by the size of its task:
  // cheap, medium or strong), the roles' defaults, [levels], [blocks] and the escalation chain.
  std::map<std::string, std::vector<std::string>> used;
  static const std::map<std::string, std::string, std::less<>> kRoleDefaults = {
      {"architect", "strong"}, {"orchestrator", "strong"}, {"navigator", "medium"}, {"tester", "cheap"},
      {"integration_tester", "medium"}, {"composer", "medium"}, {"ask", "cheap"}, {"designer", "medium"}};
  auto use = [&](const std::string& tier, std::string where) {
    if (!tier.empty()) used[tier].push_back(std::move(where));
  };
  auto by_role = [&](const std::string& role, const std::string& tier) {
    if (tier.empty()) return;
    if (tier != "auto") return use(tier, "role " + role);
    if (role == "worker") {
      for (const char* t : {"cheap", "medium", "strong"}) use(t, "worker routing");
    } else if (auto d = kRoleDefaults.find(role); d != kRoleDefaults.end()) {
      use(d->second, "role " + role);
    }
  };
  for (const auto& [role, tier] : cfg.roles) by_role(role, tier);
  for (const auto& [role, tier] : kRoleDefaults) {
    if (!cfg.roles.contains(role)) by_role(role, "auto");
  }
  if (!cfg.roles.contains("worker")) by_role("worker", "auto");
  for (const auto& [lv, tier] : cfg.levels) use(tier, fmt::format("level {}", lv));
  for (const auto& [block, tier] : cfg.block_tiers) use(tier, "block " + block);
  for (const auto& tier : cfg.escalate) use(tier, "escalation");

  struct Issue {
    AiHealth::State state;
    std::string text;
  };
  std::vector<Issue> issues;
  auto where = [&](const std::string& tier) {
    auto w = used[tier];
    if (w.size() > 3) {
      w.resize(3);
      w.emplace_back("...");
    }
    return core::join(w, ", ");
  };

  // MCP clients connected to this project (only known with a project root; no network).
  std::optional<std::vector<DiscoveredClient>> clients;
  auto client_connected = [&](const std::string& id) -> std::optional<bool> {
    if (opts.project_root.empty()) return std::nullopt;
    if (!clients) clients = discover_clients(opts);
    for (const auto& c : *clients) {
      if (c.id == id) return c.connected;
    }
    return std::nullopt;  // a client Karkas does not know: it cannot tell
  };

  // An api_key_env that was not taken, used or not: a key pasted there sits in the file (ADR 0057).
  for (const auto& [name, t] : cfg.models) {
    if (t.key_env_error.empty()) continue;
    issues.push_back({AiHealth::State::BadKeyVariable, fmt::format("[models.{}] {}", name, t.key_env_error)});
    if (h.bad_key_tier.empty()) {
      h.bad_key_tier = name;
      h.key_in_file = core::contains(t.key_env_error, "API key itself");
    }
  }

  // Logged in to the Hub: KARKAS_TOKEN or a saved token (the test hooks of opts apply).
  auto hub_logged_in = [&] {
    if (env_get(opts, "KARKAS_TOKEN")) return true;
    auto c = load_credentials(config_home_of(opts) / "karkas" / "credentials.json");
    return c && !c->access_token.empty();
  };
  std::unique_ptr<CurlTransport> owned_http;
  IHttpTransport* http = opts.http;
  std::set<std::string> missing_envs;
  std::set<std::string> unreachable;
  std::set<std::string> unconnected;
  bool uses_mcp_tier = false;
  bool uses_api_tier = false;
  for (const auto& [name, _] : used) {
    const auto* t = cfg.tier(name);
    if (t == nullptr) {
      if (!tiers_are_hints) {
        issues.push_back({AiHealth::State::UndefinedTier,
                          fmt::format("tier {} has no [models.{}] (used by {})", name, name, where(name))});
        if (h.undefined_tier.empty()) h.undefined_tier = name;
      }
      continue;
    }
    if (t->is_mcp()) {
      uses_mcp_tier = true;
      const auto client = t->bound_client();
      if (!client.empty() && !unconnected.contains(client)) {
        if (auto ok = client_connected(client); ok && !*ok) {
          unconnected.insert(client);
          issues.push_back({AiHealth::State::McpNoClient,
                            fmt::format("{} is not connected to this project (tier {}, used by {}): connect it in Project -> "
                                        "AI or `karkas ai connect {}`",
                                        mcp_client_name(client), name, where(name), client)});
          if (h.unconnected_client.empty()) h.unconnected_client = client;
        }
      }
      continue;
    }
    if (cfg.mcp()) continue;  // mode mcp: an API tier only names a strength, no key or server is used
    uses_api_tier = true;
    if (!t->key_env_error.empty()) continue;  // reported above
    if (t->provider == "karkas_ai") {  // docs/adr/0062: a login, not a key
      if (cfg.hub_url.empty()) {
        issues.push_back({AiHealth::State::HubLogin, std::string(kKarkasAiUnavailable)});
      } else if (!hub_logged_in()) {
        issues.push_back({AiHealth::State::HubLogin, fmt::format("Karkas AI is not logged in (tier {}): karkas login", name)});
      }
      continue;
    }
    if (t->model.empty()) {
      issues.push_back({AiHealth::State::UndefinedTier, fmt::format("[models.{}] has no model", name)});
      if (h.undefined_tier.empty()) h.undefined_tier = name;
      continue;
    }
    if (t->provider == "openai_compat" && is_local_url(t->base_url)) {
      if (!opts.probe_local || unreachable.contains(t->base_url)) continue;
      if (http == nullptr) {
        owned_http = std::make_unique<CurlTransport>();
        http = owned_http.get();
      }
      if (!fetch_models(t->base_url, t->api_key_env, *http, opts.probe_timeout_ms, opts.get_env)) {
        unreachable.insert(t->base_url);
        issues.push_back({AiHealth::State::LocalUnreachable, fmt::format("Cannot reach local server at {} (tier {})", t->base_url, name)});
        if (h.unreachable_url.empty()) h.unreachable_url = t->base_url;
      }
      continue;
    }
    const std::string env_name = t->key_env();
    if (!env_get(opts, env_name) && !missing_envs.contains(env_name)) {
      missing_envs.insert(env_name);
      issues.push_back({AiHealth::State::MissingKey,
                        fmt::format("Set {} in the environment (tier {}), or switch AI in Project -> AI.", env_name, name)});
      if (h.missing_env.empty()) h.missing_env = env_name;
    }
  }

  // A client whose karkas entry cannot start Karkas looks connected and serves nothing (ADR 0084).
  if ((cfg.mcp() || uses_mcp_tier) && !opts.project_root.empty()) {
    if (!clients) clients = discover_clients(opts);
    std::set<fs::path> told;  // .mcp.json is Claude Code's and any other client's: one line
    for (const auto& c : *clients) {
      if (!c.connected || c.dead_command.empty() || !told.insert(c.entry_path).second) continue;
      issues.push_back({AiHealth::State::McpNoClient,
                        fmt::format("{} cannot start Karkas: {} names \"{}\", which is not there. Connect it again in Project -> AI "
                                    "or `karkas ai connect {}`",
                                    c.name, c.entry_path.string(), c.dead_command, c.id)});
      if (h.unconnected_client.empty()) h.unconnected_client = c.id;
    }
  }

  const std::string launch = cfg.mcp() ? resolve_launch(cfg, opts) : std::string();
  if (cfg.mcp()) {
    if (launch == "auto") {
      // The clients of the project start by themselves (ADR 0076): resolve_launch found at least one.
    } else if (launch == "custom") {
      if (core::trim(cfg.mcp_launch_template).empty()) {
        issues.push_back({AiHealth::State::McpNoClient, "[agents] launch = \"custom\" needs [agents] launch_template"});
      }
    } else if (!launch.empty()) {
      std::string cmd = (cfg.mcp_launch_command.empty() || (launch != "claude" && cfg.mcp_launch_command == "claude"))
                            ? launch
                            : cfg.mcp_launch_command;
      if (exe_find(opts, cmd).empty()) {
        issues.push_back({AiHealth::State::McpNoClient,
                          fmt::format("[agents] launch = \"{}\" needs '{}' on PATH", launch, cmd)});
      }
    } else if (!opts.project_root.empty()) {
      // Every turn waits for a client: at least one must have karkas registered for this project.
      if (!clients) clients = discover_clients(opts);
      bool any = std::any_of(clients->begin(), clients->end(), [](const DiscoveredClient& c) { return c.connected; });
      if (!any) {
        issues.push_back({AiHealth::State::McpNoClient,
                          "No MCP client has karkas registered for this project: connect one in Project -> AI or `karkas ai "
                          "connect <client>`"});
      }
    }
  }

  for (const auto& i : issues) h.issues.push_back(i.text);
  if (!issues.empty()) {
    const auto worst = std::min_element(issues.begin(), issues.end(), [](const Issue& a, const Issue& b) {
      return static_cast<int>(a.state) < static_cast<int>(b.state);
    });
    h.state = worst->state;
    h.detail = worst->text;
    switch (h.state) {
      case AiHealth::State::BadKeyVariable:
        h.summary = h.key_in_file ? "API key in karkas.toml" : fmt::format("bad api_key_env in [models.{}]", h.bad_key_tier);
        break;
      case AiHealth::State::MissingKey:
        h.summary = h.missing_env + " not set";
        break;
      case AiHealth::State::HubLogin:
        h.summary = "Karkas AI: not logged in";
        break;
      case AiHealth::State::LocalUnreachable:
        h.summary = "Local AI offline";
        break;
      case AiHealth::State::UndefinedTier:
        h.summary = fmt::format("no [models.{}]", h.undefined_tier);
        break;
      case AiHealth::State::McpNoClient:
        h.summary = h.unconnected_client.empty() ? std::string("MCP client missing")
                                                 : mcp_client_name(h.unconnected_client) + " not connected";
        break;
      default:
        h.summary = "AI not configured";
        break;
    }
    return h;
  }
  h.state = AiHealth::State::Ready;
  if (cfg.mcp()) {
    std::string started = launch;
    if (launch == "auto") {
      std::vector<std::string> names;
      for (const auto& id : launch_clients(cfg, opts)) names.push_back(mcp_client_name(id));
      started = core::join(names, ", ");
    }
    h.summary = launch == "custom"      ? "MCP (custom launcher)"
                : !launch.empty()       ? fmt::format("MCP (launch: {})", started)
                : cfg.mcp_claude_only() ? "MCP (Claude Code)"
                                        : "MCP";
  } else {
    h.summary = uses_mcp_tier && uses_api_tier ? "API + MCP" : uses_mcp_tier ? "MCP" : "API";
  }
  return h;
}

std::string discovery_to_json(const DiscoveryResult& res, const fs::path& project_root, const core::Config* cfg,
                              const AiHealth* health) {
  json j;
  j["apis"] = json::array();
  for (const auto& a : res.apis) {
    j["apis"].push_back({{"id", a.preset_id},
                         {"name", a.name},
                         {"provider", a.provider},
                         {"base_url", a.base_url},
                         {"api_key_env", a.api_key_env},
                         {"local", a.local},
                         {"ready", a.ready},
                         {"installed", a.installed},
                         {"status", a.status},
                         {"models", a.models},
                         {"default_strong", a.default_strong},
                         {"default_medium", a.default_medium},
                         {"default_cheap", a.default_cheap}});
  }
  j["clients"] = json::array();
  for (const auto& c : res.clients) {
    j["clients"].push_back({{"id", c.id},
                            {"name", c.name},
                            {"found", c.found},
                            {"connected", c.connected},
                            {"dead_command", c.dead_command},
                            {"binary", c.binary},
                            {"config_path", c.config_path.string()},
                            {"can_launch", c.can_launch},
                            {"launch_experimental", c.launch_experimental},
                            {"status", c.status}});
  }
  if (!project_root.empty() && cfg != nullptr && health != nullptr) {
    j["project"] = {{"root", project_root.string()},
                    {"mode", cfg->agents_mode},
                    {"health", health->summary},
                    {"detail", health->detail},
                    {"issues", health->issues}};
  }
  return j.dump(2) + "\n";
}

}  // namespace kk::llm

namespace kk::llm {

kk::VoidResult set_claude_chat_model(const std::filesystem::path& project_root, const std::string& model) {
  auto r = edit_claude_settings(core::normalize(project_root), [&](nlohmann::ordered_json& j) {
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

}  // namespace kk::llm
