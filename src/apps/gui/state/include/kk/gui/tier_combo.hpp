#pragma once
#include <string>
#include <vector>

#include "kk/gui/ai_link.hpp"

namespace kk::gui {

// Chooses one of the AIs of the project, or none; `*out` is its name when the choice changed (true).
bool tier_combo(const AiLink& ai, const char* id, const std::string& current, const char* none_label, std::string* out);

// How much a model thinks (docs/adr/0109): the name of a level, and the choice of one of `levels` or of none (`none_label`). A level in the
// file that is not among them is shown as it is. `*out` as above.
std::string effort_name(const std::string& level);
bool effort_combo(const char* id, const std::string& current, const char* none_label, const std::vector<std::string>& levels, std::string* out);

}  // namespace kk::gui
