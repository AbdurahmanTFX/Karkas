#pragma once
// Pages of the settings that need no open project, and the reference (docs/gui.md, in the binary): drawn in
// the settings window of a project (settings_window.hpp) and on the start page (docs/adr/0071).
#include "kk/gui/settings.hpp"

namespace kk::gui {

// Language, text size, motion; `width` 0 = the space left. True when something changed.
bool appearance_page(GuiSettings& s, float width = 0);
// Colors and sizes of the blocks on the schema, for an open project. True when something changed.
bool schema_page(GuiSettings& s);
// The keys of every tool, panel and command: a click on the keys, then the new ones. True when something changed.
bool keys_page(GuiSettings& s);
// How to work with the window, in the language of the interface; as wide as the space left, at most `width`.
void guide_page(float width);

}  // namespace kk::gui
