#pragma once
// Edits of a karkas.toml that keep the rest of its text.
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/llm/presets.hpp"

namespace kk::llm {

std::string toml_quote(std::string_view v);

// Inserts or updates a model price line under [prices] without disturbing existing entries.
std::string upsert_price(std::string_view toml_text, const std::string& model, const PresetTier& p);

// The roles, levels and blocks of both modes that name one of `tiers` leave `text` (they go back to their defaults);
// `unpinned` gets each as "<section>.<key>", `escalations` the routings that still name one.
kk::VoidResult unpin_tiers(std::string& text, const core::Config& was, const std::set<std::string>& tiers, std::vector<std::string>& unpinned,
                           std::vector<std::string>& escalations);

}  // namespace kk::llm
