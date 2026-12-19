#pragma once
// How blocks, links, tickets and roles look and are named, the same in every panel.
#include <imgui.h>

#include <cstddef>
#include <string>

#include "kk/gui/icons.hpp"
#include "kk/gui/theme_colors.hpp"

namespace kk::gui {

// An agent's role in the language of the interface.
std::string tr_role(const std::string& role);
// An agent a message may be given to, as a name (docs/adr/0072).
std::string agent_title(const std::string& agent);
// Status colors (14.5), bright enough for a dark theme.
ImVec4 status_color(const std::string& s);
ImVec4 ticket_status_color(const std::string& s);
ImVec4 link_color(const std::string& kind);
// The i-th color of a sequence of well-separated hues (golden ratio steps): all equally light and equally
// quiet (OKLCH), so no block shouts over the others (docs/adr/0071).
ImVec4 palette_color(std::size_t i, float alpha = 1.0f);
ImVec4 with_alpha(ImVec4 c, float a);
// The icon of a block in lists.
Icon kind_icon(const std::string& kind, bool open = false);

// The colors of the kinds of a block in lists.
inline const theme::Ink kFolderColor{theme::kTextMuted};
inline const theme::Ink kEntryColor{theme::kGreen};
inline const theme::Ink kSharedColor{theme::kPurple};

}  // namespace kk::gui
