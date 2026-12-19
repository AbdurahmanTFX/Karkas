#pragma once
#include <string>

#include "kk/gui/ai_link.hpp"

namespace kk::gui {

// Chooses one of the AIs of the project, or none; `*out` is its name when the choice changed (true).
bool tier_combo(const AiLink& ai, const char* id, const std::string& current, const char* none_label, std::string* out);

}  // namespace kk::gui
