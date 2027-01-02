#pragma once
// Small IDE-style widgets on top of ImGui: flat icon buttons, toggles, section headers,
// badges, colored diffs.
#include <imgui.h>

#include <string>
#include <vector>

#include "kk/gui/icons.hpp"

struct ImGuiTabBar;

namespace kk::gui::ui {

// Before a dialog (BeginPopupModal): in the middle of the main window, `want_em` font units large (a zero axis fits
// its content), never larger than the window, resizable down to `least_em`.
void dialog_size(ImVec2 want_em, ImVec2 least_em = ImVec2(16, 0));
// Right after a dialog began: back onto the main window when it is outside (the window got smaller), and as high as its content needs when
// dialog_size left the height to it, until the person gives it a height.
void dialog_keep_inside();

// Flat button with an icon; highlighted when `on`. What it does is in its tooltip (also while it is disabled).
// `text` is for values (a ticket, a block, a model) and for the next step of an answer, not for tools.
bool icon_button(const char* id, Icon icon, const char* tooltip = nullptr, bool on = false, const char* text = nullptr);
// A tooltip of two lines: what the button does, then its key or what to know about it.
[[nodiscard]] std::string tip(const char* what, const char* more);

// A tool bar that fits its panel (ADR 0043): between begin and end an item that does not fit on the row starts
// a new one. `end` returns the width of the bar on one row.
void tool_row_begin();
[[nodiscard]] float tool_row_end();
// Before an item of the bar that is not an icon button (a separator, a text): a new row when it does
// not fit on this one.
void tool_fit(float width);
// An icon button that flips `*v` when clicked.
bool toggle(const char* id, Icon icon, const char* tooltip, bool* v);
// Uppercase-style title of a side panel or a section (heading font, muted); with `reserve`, shortened
// with "…" to leave that much room on its right (the panel's buttons).
void panel_title(const char* text, float reserve = -1.0f);
// Collapsible section header like the side bar of an IDE.
bool section(const char* label, bool default_open = true);
// The width of an icon_button with a text, to keep room for it beside other things.
[[nodiscard]] float icon_button_width(Icon icon, const char* text);
[[nodiscard]] float button_width(const char* text);  // of ImGui::Button and SmallButton
[[nodiscard]] float pill_width(const char* text);    // of status_pill
// Rounded pill with text.
void badge(const std::string& text, ImVec4 bg, ImVec4 fg);
// A chip (ADR 0071): a tinted box with a thin edge, its text in the color. As a button with `id`: true when
// clicked; `height` 0 = a line of text with a little room.
bool chip(const char* id, const std::string& text, ImU32 color, const char* tooltip = nullptr, float height = 0.0f);
[[nodiscard]] float chip_width(const std::string& text);
// A number in a small box; `right_center` is the middle of its right side.
void count_badge(ImDrawList* dl, ImVec2 right_center, const char* text);
// A filling bar: the part done glides to `fraction`.
void progress(const char* id, float fraction, ImU32 color, float width = -1.0f);
// The main action of a place: filled with the accent color.
// A signal color as a ground for white words: on a dark theme these colors are too bright for it.
ImU32 filled(ImU32 color);
// The main action of a place: white words on a filled button. `fill` 0 = the accent of the palette.
bool primary_button(const std::string& label, ImVec2 size = ImVec2(0, 0), ImU32 fill = 0);
// Words with a line under the chosen one that glides to it. They stay inside the panel: in a narrow one nearer to each other,
// then in more rows. True when `*sel` changed.
struct TextTab {
  std::string text;
  int count = 0;     // after the word when it is not 0: that many wait for somebody
  std::string note;  // after the word, quiet: "2/7"
};
bool text_tabs(const char* id, const std::vector<TextTab>& tabs, int* sel);
// The same line for a tab bar of ImGui, whose tabs show nothing else of it; `id`: of this bar. `ground`: the chosen tab is tinted too.
void tab_line(ImDrawList* dl, const ImGuiTabBar& bar, ImGuiID id, bool ground = false);
// A panel with nothing to show: an icon, one line and, when there is something to do about it, a button.
// True when it is pressed.
bool empty_state(Icon icon, const char* text, const char* button = nullptr);
// Before BeginPopup of a button's menu: it opens under the last item, not over it (`right`: the right edges meet).
void menu_under(bool right = false);
// A field to search in: a magnifier, the text, the key that leads here while it is empty and not in use.
// True when the text changed; Esc empties it.
bool search_box(const char* id, std::string* text, const char* hint, float width, bool focus = false, bool large = true);
// A round button with an icon; `fill` 0: no background until the mouse is over it.
bool round_button(const char* id, Icon icon, float diameter, ImU32 fill, ImU32 color, const char* tooltip = nullptr);
// A soft light around a box (the focused input, the chosen block): `strength` 0..1.
void glow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 color, float strength, float reach = 10.0f);
// A dot grid over [a, b] (the schema, the start page); `offset` moves it, `step` px between dots.
void dot_grid(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 offset, float step, float alpha = 1.0f);
// Background and text of a row the mouse is over or that is chosen; the color glides.
void row_highlight(ImDrawList* dl, ImGuiID id, ImVec2 a, ImVec2 b, bool hovered, bool selected);
// A chevron that turns from "closed" (right) to "open" (down); `open` 0..1.
void chevron(ImDrawList* dl, ImVec2 center, float size, float open, ImU32 color);
// Status as a colored dot + text.
void status_pill(const char* text, ImVec4 color);
// Text with + / - lines colored like a diff, in the monospace font.
void diff_text(const std::string& text);
// KSL text (card, ticket) with the directive words colored like a code editor.
void ksl_text(const std::string& text);
// Muted text.
void muted(const char* fmt, ...) IM_FMTARGS(1);
// Key-value row inside a two-column table.
void prop(const char* key, const std::string& value);

// A splitter at the cursor between two areas: vertical (side by side, `*size` = width of the
// first) or horizontal (one above the other, `*size` = height of the first). Dragging keeps
// `*size` within [min_a, total - min_b]; the cursor shows the resize arrows. True while moved.
bool vsplitter(const char* id, float* size, float min_a, float min_b, float total, float height);
bool hsplitter(const char* id, float* size, float min_a, float min_b, float total, float width);
// The "hand" cursor over the last item (something to click).
void hand_on_hover();
// Mouse cursor for the frame: "hand" over clickable items unless something else set a cursor
// (text input, resize). Call once at the end of the frame; `skip` when the schema canvas owns it.
void update_cursor(bool skip);
// KSL text (ticket, card, change) wrapped to the available width: directive words colored,
// continuation lines aligned after them, "--- section" lines as headers.
void ksl_wrapped(const std::string& text);
// A small copy icon: puts `text` on the clipboard and shows a check mark for a moment.
bool copy_button(const char* id, const std::string& text);
// The longest prefix of `s` (whole UTF-8 characters) that fits `width`, with "…" when cut.
std::string ellipsize(const std::string& s, float width);
// The same for a path: its end stays, "…/src/main.cpp".
std::string ellipsize_path(const std::string& s, float width);
// SameLine when `width` more still fits into the line, else the next item starts a new line.
void same_line_if_fits(float width, float spacing = -1.0f);
// What follows goes to the right end of this line, or on a line of its own when the last item reaches that far.
void same_line_right(float width);
// A name and its number or sum over the whole width left (of the window or the table cell): the value at the right
// end, the name cut before it (whole in a tooltip). An icon or a dot may stand before, on the same line.
void name_value(const std::string& name, const std::string& value);
// A status dot at the cursor (pulsing yellow while an agent works on the block).
void status_dot(const std::string& status, bool active, double pulse);
// "PORTS (3)", and just "PORTS" for none; `id`: "###..." of the section.
std::string counted(const char* name, std::size_t n, const char* id);

}  // namespace kk::gui::ui
