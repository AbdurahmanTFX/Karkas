#pragma once
// The look of the settings (docs/adr/0071): groups of rows in one box. A row has its name and a quiet line at
// the left, its control at the right (under the name when the window is narrow).
#include <imgui.h>

#include <span>
#include <string>

#include "kk/gui/icons.hpp"

namespace kk::gui::ui {

// A group: its title over the box ("" = none), rows, the end; `width` 0 = the space left.
void group_begin(const char* title, float width = 0);
// A title with a control at its right end, before group_begin(""): leaves the cursor where the control goes.
void group_title(const char* title, float width, float control);
void group_end();
struct Row {
  std::string name;
  std::string note;             // the quiet line under the name, "" = none
  float control = 0;            // width of the control; the cursor is left where it goes
  Icon icon = Icon::Count;      // before the name, Count = none
  ImU32 icon_color = 0;         // 0 = muted
  ImU32 note_color = 0;         // 0 = muted
  bool on = true;               // false: the name is quiet too
};
// The next row. Returns the width the control has (less than asked for in a very narrow window).
float row(const Row& r);
// A row that is one button ("+ Another AI"): true when pressed.
bool row_button(const char* id, Icon icon, const char* text);
// A row that is a button from edge to edge, with `at_end` at its right: true when pressed.
bool row_press(const char* id, Row r, Icon at_end, const char* tip);
// Room inside the group for anything else; returns its width, `row_free_end` closes it.
float row_free_begin();
void row_free_end();

// On or off: the knob slides. True when clicked.
bool switch_button(const char* id, bool* on);
[[nodiscard]] float switch_width();
// One of a few words in one box: the chosen one is filled, the fill glides. True when `*at` changed.
// `tips`: what is said about each under the mouse, for icons in place of words.
bool segmented(const char* id, std::span<const char* const> words, int* at, std::span<const char* const> tips = {});
[[nodiscard]] float segmented_width(std::span<const char* const> words);
// Cards with a small window in the colors of each palette, as many in a row as fit in `width`; the chosen one has
// an edge and a tick. True when another one was clicked: `*key` is its key.
bool palette_cards(const char* id, float width, std::string* key);

}  // namespace kk::gui::ui
