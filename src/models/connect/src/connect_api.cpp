#include "kk/models/connect_api.hpp"

#include "toml_text.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"
#include "kk/project/own_agents.hpp"

namespace kk::models {

namespace fs = std::filesystem;

namespace {

bool is_embedding_model(std::string_view name) {
  auto low = base::to_lower(std::string(name));
  return base::contains(low, "embed") || base::contains(low, "bge-") || base::contains(low, "rerank") ||
         base::contains(low, "whisper") || base::contains(low, "tts") || base::contains(low, "moderation");
}

// Rough heuristic size in billions of parameters from model tag (e.g. "qwen2.5-coder:32b" -> 32).
int model_param_score(std::string_view name) {
  auto low = base::to_lower(std::string(name));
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
  auto low = base::to_lower(std::string(name));
  return base::contains(low, "coder") || base::contains(low, "code") || base::contains(low, "deepseek") ||
         base::contains(low, "qwen") || base::contains(low, "devstral");
}

// "api.deepseek.com" of "https://api.deepseek.com/v1".
std::string url_host(std::string_view url) {
  if (auto p = url.find("://"); p != std::string_view::npos) url.remove_prefix(p + 3);
  url = url.substr(0, url.find('/'));
  return base::to_lower(std::string(url));
}

}  // namespace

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

Result<std::string> apply_api_preset(const fs::path& project_root, const DiscoveredApi& api, const std::string& strong_model,
                                         const std::string& medium_model, const std::string& cheap_model) {
  if (!project::own_agents_on()) return kk::fail("config", project::kOwnAgentsOff);
  std::string m_strong = !strong_model.empty() ? strong_model : api.default_strong;
  std::string m_medium = !medium_model.empty() ? medium_model : (!api.default_medium.empty() ? api.default_medium : m_strong);
  std::string m_cheap = !cheap_model.empty() ? cheap_model : (!api.default_cheap.empty() ? api.default_cheap : m_medium);
  if (m_strong.empty()) return kk::fail("config", fmt::format("preset '{}' has no model name; specify a model", api.preset_id));

  fs::path toml_path = project_root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = base::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }

  auto set_val = [&](std::string_view sec, std::string_view key, const std::optional<std::string>& val) -> VoidResult {
    auto r = project::set_config_value(text, sec, key, val);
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

  // Write known prices for cloud presets so `karkas cost` and `check_price` work immediately.
  if (const auto* preset = find_provider_preset(api.preset_id); preset != nullptr && !preset->local) {
    std::set<std::string> added;
    for (const auto& pt : {preset->strong, preset->medium, preset->cheap}) {
      if (!pt.model.empty() && added.insert(pt.model).second) {
        text = upsert_price(text, pt.model, pt);
      }
    }
  }

  if (auto r = set_val("agents", "mode", std::string("api")); !r) return std::unexpected(r.error());

  project::Config probe;
  if (auto r = project::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = base::write_file(toml_path, text); !r) return std::unexpected(r.error());
  return fmt::format("configured {} ({} / {} / {}) in {}", api.name, m_strong, m_medium, m_cheap, toml_path.string());
}

Result<std::string> add_api_tier(const fs::path& project_root, const std::string& tier_name, const DiscoveredApi& api,
                                     const std::string& model) {
  if (!project::own_agents_on()) return kk::fail("config", project::kOwnAgentsOff);
  if (tier_name.empty()) return kk::fail("config", "tier name is required");
  std::string mdl = !model.empty() ? model : api.default_strong;
  if (mdl.empty()) return kk::fail("config", fmt::format("preset '{}' has no model name; specify a model", api.preset_id));

  fs::path toml_path = project_root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = base::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  auto set_val = [&](std::string_view sec, std::string_view key, const std::optional<std::string>& val) -> VoidResult {
    auto r = project::set_config_value(text, sec, key, val);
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
  project::Config probe;
  if (auto r = project::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = base::write_file(toml_path, text); !r) return std::unexpected(r.error());
  return fmt::format("added [models.{}] ({}: {}) in {}", tier_name, api.name, mdl, toml_path.string());
}

Result<ApiDisconnectResult> disconnect_api(const fs::path& project_root, const DiscoveredApi& api) {
  if (project_root.empty()) return kk::fail("config", "no project directory specified");
  const fs::path toml_path = base::normalize(project_root) / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = base::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  project::Config was;
  if (auto r = project::apply_config_text(was, text, toml_path.string()); !r) return std::unexpected(r.error());
  // Its tiers: the same provider at the same server (the same rule karkas-gui shows "connected" by).
  std::set<std::string> tiers;
  for (const auto& [name, t] : was.models) {
    if (t.provider != api.provider || !t.of.empty()) continue;
    const bool same = api.provider == "anthropic" ? t.base_url.empty() : url_host(t.base_url) == url_host(api.base_url);
    if (same) tiers.insert(name);
  }
  if (tiers.empty()) return kk::fail("config", fmt::format("{} is not connected to this project", api.name));
  ApiDisconnectResult out;
  out.tiers.assign(tiers.begin(), tiers.end());
  std::vector<std::string> escalations;
  if (auto r = unpin_tiers(text, was, tiers, out.unpinned, escalations); !r) return std::unexpected(r.error());
  for (const auto& t : tiers) text = project::remove_config_section(text, "models." + t);
  project::Config probe;
  if (auto r = project::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = base::write_file(toml_path, text); !r) return std::unexpected(r.error());
  std::vector<std::string> sections;
  for (const auto& t : out.tiers) sections.push_back("[models." + t + "]");
  out.summary = fmt::format("Disconnected {}: removed {}", api.name, base::join(sections, ", "));
  if (!out.unpinned.empty()) out.summary += fmt::format("; back to their defaults: {}", base::join(out.unpinned, ", "));
  if (!escalations.empty()) out.next_step = fmt::format("Take {} out of {} in karkas.toml.", base::join(out.tiers, ", "), base::join(escalations, ", "));
  return out;
}

}  // namespace kk::models
