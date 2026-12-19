#include "kk/llm/clients.hpp"

#include "machine.hpp"

#include <array>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"

namespace kk::llm {

using json = nlohmann::json;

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

}  // namespace kk::llm
