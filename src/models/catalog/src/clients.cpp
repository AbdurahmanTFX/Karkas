#include "kk/models/clients.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/machine.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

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

std::vector<std::string> client_effort_levels(std::string_view client) {
  if (client == "agy") return {"none", "low", "medium", "high", "xhigh", "max"};
  if (client == "codex") return {"minimal", "low", "medium", "high", "xhigh"};
  if (client == "claude" || client.empty() || client == "any" || client == "generic") return {"low", "medium", "high", "xhigh", "max"};
  return {};
}

std::vector<std::string> effort_levels(const project::ModelTier& tier) {
  if (tier.is_mcp()) return client_effort_levels(tier.mcp_client);
  // Each server behind an API like OpenAI's knows some of these; it says so itself when it does not know the one chosen.
  if (tier.provider == "openai_compat") return {"none", "minimal", "low", "medium", "high", "xhigh", "max"};
  return {"low", "medium", "high", "xhigh", "max"};
}

namespace {

// Least first; the names of the models of Antigravity end in one of them.
constexpr std::array<std::string_view, 7> kEfforts = {"none", "minimal", "low", "medium", "high", "xhigh", "max"};

// "gemini-4-neon-high" -> {"gemini-4-neon", 4}; -1: no level at its end.
std::pair<std::string_view, int> family(std::string_view model) {
  const auto dash = model.rfind('-');
  if (dash == std::string_view::npos) return {model, -1};
  const auto it = std::ranges::find(kEfforts, model.substr(dash + 1));
  return it == kEfforts.end() ? std::pair(model, -1) : std::pair(model.substr(0, dash), static_cast<int>(it - kEfforts.begin()));
}

struct Known {
  std::string id, name;
};
Known read_line(const std::string& line) {
  const auto tab = line.find('\t');
  return {line.substr(0, tab), tab == std::string::npos ? std::string() : line.substr(tab + 1)};
}

std::vector<int> levels_of(std::string_view base, const std::vector<std::string>& known) {
  std::vector<int> out;
  for (const auto& line : known) {
    const auto id = line.substr(0, line.find('\t'));
    if (const auto [b, level] = family(id); b == base && level >= 0) out.push_back(level);
  }
  std::ranges::sort(out);
  return out;
}

// One line for all the models that differ only in how much they think.
std::vector<ModelOffer> offers_of(const std::vector<std::string>& known) {
  std::vector<ModelOffer> out;
  std::set<std::string, std::less<>> seen;
  for (const auto& line : known) {
    const auto k = read_line(line);
    const auto [base, level] = family(k.id);
    if (!seen.emplace(base).second) continue;
    if (level < 0) {
      out.push_back({.model = k.id, .name = k.name.empty() ? k.id : k.name, .efforts = {}});
      continue;
    }
    const auto levels = levels_of(base, known);
    // As much as most of them do by themselves: medium, or the nearest to it.
    const int middle = *std::ranges::min_element(levels, {}, [](int l) { return std::abs(l - 3); });
    ModelOffer o{.model = fmt::format("{}-{}", base, kEfforts[static_cast<std::size_t>(middle)]), .name = k.name.substr(0, k.name.rfind(" (")), .efforts = {}};
    if (o.name.empty()) o.name = std::string(base);
    for (const int l : levels) o.efforts.emplace_back(kEfforts[static_cast<std::size_t>(l)]);
    out.push_back(std::move(o));
  }
  return out;
}

// "claude-opus-5-5" -> "Opus 5.5", "claude-3-5-haiku-20241022" -> "3.5 Haiku"; an id of another form stays as it is.
std::string claude_name(const std::string& id) {
  constexpr std::string_view kVendor = "claude-";
  if (!id.starts_with(kVendor)) return id;
  std::string out;
  bool number = false;  // the part before was one: "5-5" is 5.5
  for (const auto& part : base::split(std::string_view(id).substr(kVendor.size()), '-')) {
    const bool digits = !part.empty() && std::ranges::all_of(part, [](char c) { return c >= '0' && c <= '9'; });
    if (!digits && (part.empty() || !std::ranges::all_of(part, [](char c) { return c >= 'a' && c <= 'z'; }))) return id;
    if (digits && part.size() == 8) continue;  // the day it came out
    if (!out.empty()) out += digits && number ? '.' : ' ';
    out += part;
    if (!digits) out[out.size() - part.size()] = static_cast<char>(part[0] - 'a' + 'A');
    number = digits;
  }
  return out.empty() ? id : out;
}

}  // namespace

std::filesystem::path known_models_file(std::string_view client, const DiscoverOptions& opts) {
  const auto data = opts.home ? *opts.home / ".local" / "share" : base::data_home();
  return data / "karkas" / "models" / (std::string(client) + ".txt");
}

std::vector<std::string> known_client_models(std::string_view client, const DiscoverOptions& opts) {
  const auto text = client.empty() ? Result<std::string>(std::string()) : base::read_file(known_models_file(client, opts));
  std::vector<std::string> out;
  if (!text) return out;
  for (const auto& line : base::split(*text, '\n')) {
    if (!base::trim(line).empty()) out.push_back(line);
  }
  return out;
}

std::vector<ModelOffer> model_offers(const project::ModelTier& tier, std::string_view client, const DiscoverOptions& opts) {
  if (tier.is_mcp()) {
    const auto bound = tier.bound_client();
    if (!bound.empty()) client = bound;
    // Claude Code and Gemini CLI have names for the newest model of each kind.
    if (client == "claude") return {{"haiku", "Haiku", {}}, {"sonnet", "Sonnet", {}}, {"opus", "Opus", {}}, {"fable", "Fable", {}}};
    if (client == "gemini") return {{"flash-lite", "Flash-Lite", {}}, {"flash", "Flash", {}}, {"pro", "Pro", {}}};
    // learn.chatgpt.com/docs/models, read on 2026-12-26: for a sign-in with ChatGPT.
    if (client == "codex") return {{"gpt-6-luna", "GPT-6 Luna", {}}, {"gpt-6.1-terra", "GPT-6.1 Terra", {}}, {"gpt-6.2-sol", "GPT-6.2 Sol", {}}, {"gpt-6.3-astra", "GPT-6.3 Astra", {}}};
    return offers_of(known_client_models(client, opts));
  }
  std::vector<ModelOffer> out;
  for (const auto& p : provider_presets()) {
    if (p.local || p.provider != tier.provider || (tier.provider == "openai_compat" && p.base_url != tier.base_url)) continue;
    for (const auto& m : p.suggested_models) out.push_back({.model = m, .name = claude_name(m), .efforts = {}});
    // An older model of the project has its name too.
    if (tier.provider == "anthropic" && !tier.model.empty() && std::ranges::find(out, tier.model, &ModelOffer::model) == out.end())
      out.push_back({.model = tier.model, .name = claude_name(tier.model), .efforts = {}});
    break;
  }
  return out;
}

std::string offered_name(const std::vector<ModelOffer>& offers, std::string_view model) {
  const auto base = family(model).first;
  for (const auto& o : offers) {
    if (o.model == model || (!o.efforts.empty() && family(o.model).first == base)) return o.name;
  }
  return {};
}

bool names_its_effort(std::string_view model, const std::vector<std::string>& known) {
  const auto [base, level] = family(model);
  return level >= 0 && !levels_of(base, known).empty();
}

std::string model_that_thinks(const std::string& model, std::string_view effort, const std::vector<std::string>& known) {
  const auto want = std::ranges::find(kEfforts, effort);
  if (want == kEfforts.end() || !names_its_effort(model, known)) return model;
  const auto base = family(model).first;
  const auto levels = levels_of(base, known);
  int best = levels.front();
  for (const int l : levels) {
    if (l <= want - kEfforts.begin()) best = l;
  }
  return fmt::format("{}-{}", base, kEfforts[static_cast<std::size_t>(best)]);
}

std::string mcp_client_from_info(std::string_view client_info_name) {
  const auto low = base::to_lower(std::string(client_info_name));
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
    if (base::contains(low, word)) return id;
  }
  return {};
}

std::string mcp_tier_model(const project::ModelTier& tier) {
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

std::string tier_display_model(const project::ModelTier& tier) {
  if (!tier.is_mcp()) return tier.model;
  if (auto m = mcp_tier_model(tier); !m.empty()) return m;
  return tier.mcp_client.empty() ? std::string("MCP client") : mcp_client_name(tier.mcp_client);
}

std::string client_model(std::string_view client, const DiscoverOptions& opts) {
  if (client == "codex") {  // ~/.codex/config.toml, above its first table
    auto toml = base::read_file(home_of(opts) / ".codex" / "config.toml");
    if (!toml) return {};
    static const std::regex named(R"re(^\s*model\s*=\s*["']([^"']+)["'])re");
    for (const auto& line : base::split(*toml, '\n')) {
      if (base::trim(line).starts_with('[')) break;
      if (std::smatch m; std::regex_search(line, m, named)) return m[1].str();
    }
    return {};
  }
  if (client != "agy") return {};
  auto text = base::read_file(home_of(opts) / ".gemini" / "antigravity-cli" / "settings.json");
  if (!text) return {};
  auto j = json::parse(*text, nullptr, false, true);
  return j.is_object() && j.contains("model") && j["model"].is_string() ? j["model"].get<std::string>() : std::string();
}

std::string find_client_program(const std::string& name, const DiscoverOptions& opts) { return exe_find(opts, name); }

}  // namespace kk::models
