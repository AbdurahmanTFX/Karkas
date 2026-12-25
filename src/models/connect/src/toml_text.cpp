#include "toml_text.hpp"

#include <algorithm>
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
#include "kk/base/text.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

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

std::string upsert_price(std::string_view toml_text, const std::string& model, const PresetTier& p) {
  if (model.empty() || (p.input_price <= 0.0 && p.output_price <= 0.0)) return std::string(toml_text);
  std::string entry = fmt::format("{} = {{ input = {:.4g}, output = {:.4g}{} }}", toml_quote(model), p.input_price, p.output_price,
                                  p.cache_read >= 0.0 ? fmt::format(", cache_read = {:.4g}", p.cache_read) : "");
  auto lines = base::split(toml_text, '\n', false);
  if (!lines.empty() && lines.back().empty()) lines.pop_back();
  std::size_t prices_start = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    auto t = base::trim(lines[i]);
    if (t.starts_with("[prices]") && !t.starts_with("[[")) {
      prices_start = i + 1;
      break;
    }
  }
  std::string key_prefix = toml_quote(model);
  if (prices_start == lines.size() && (lines.empty() || !base::trim(lines.back()).starts_with("[prices]"))) {
    if (!lines.empty() && !base::trim(lines.back()).empty()) lines.emplace_back("");
    lines.emplace_back("[prices]");
    lines.push_back(entry);
  } else {
    std::size_t end = prices_start;
    while (end < lines.size()) {
      auto t = base::trim(lines[end]);
      if (t.starts_with("[") && !t.starts_with("[[")) break;
      ++end;
    }
    for (std::size_t i = prices_start; i < end; ++i) {
      auto t = base::trim(lines[i]);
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

VoidResult unpin_tiers(std::string& text, const project::Config& was, const std::set<std::string>& tiers, std::vector<std::string>& unpinned,
                           std::vector<std::string>& escalations) {
  auto unpin = [&](const std::string& sec, const std::string& key) -> VoidResult {
    auto r = project::set_config_value(text, sec, key, std::nullopt);
    if (!r) return std::unexpected(r.error());
    if (*r == text) return {};  // a default, not written in the file: nothing to take back
    text = std::move(*r);
    unpinned.push_back(sec + "." + key);
    return {};
  };
  // "claude:sonnet" is of the AI `claude` (docs/adr/0109).
  const auto of_them = [&](const std::string& tier) { return tiers.contains(tier) || tiers.contains(tier.substr(0, tier.find(':'))); };
  for (const auto& [prefix, maps] : {std::pair<std::string, const project::ModelMaps*>{"", &was.api_maps}, {"mcp.", &was.mcp_maps}}) {
    for (const auto& [role, tier] : maps->roles) {
      if (!of_them(tier)) continue;
      if (auto r = unpin(prefix + "roles", role); !r) return r;
    }
    for (const auto& [level, tier] : maps->levels) {
      if (!of_them(tier)) continue;
      if (auto r = unpin(prefix + "levels", std::to_string(level)); !r) return r;
    }
    for (const auto& [block, tier] : maps->block_tiers) {
      if (!of_them(tier)) continue;
      if (auto r = unpin(prefix + "blocks", block); !r) return r;
    }
    if (of_them(maps->task)) {
      if (auto r = unpin(prefix + "routing", "task"); !r) return r;
    }
    if (std::any_of(maps->escalate.begin(), maps->escalate.end(), of_them)) {
      escalations.push_back("[" + prefix + "routing] escalate");
    }
  }
  return {};
}

}  // namespace kk::models
