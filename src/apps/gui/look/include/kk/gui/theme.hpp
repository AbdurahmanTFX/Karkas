#pragma once
// Look of karkas-gui (docs/adr/0071): the colors of the chosen palette (theme_colors.hpp), rounded cards, Inter for the interface and JetBrains Mono for code (both embedded, so it looks the same
// everywhere), and the icon glyphs.
#include <imgui.h>

#include <string>
#include <string_view>

#include "kk/gui/theme_colors.hpp"

namespace kk::gui::theme {

ImVec4 accent(float alpha = 1.0f);
ImVec4 col(ImU32 c);
ImVec4 col(ImU32 c, float alpha);
ImU32 with_alpha(ImU32 c, float alpha);
ImU32 mix(ImU32 a, ImU32 b, float t);  // a → b
// A color by lightness 0..1, chroma and hue in degrees (OKLCH): equal L looks equally bright in every hue.
ImVec4 oklch(float l, float c, float h, float alpha = 1.0f);

void apply(float scale);  // ImGui style and colors

// The palette with this key (kPalettes; the first one when there is none), dark or light. `glide`: its colors come
// in softly, else they are there at once.
void use(std::string_view key, bool light, bool glide = true);
const Palette& used();
[[nodiscard]] bool light();
// Another palette as it would look now: dark or light, or on the way between.
Colors colors_of(const Palette& p);
// Black of a shadow, 0..255: on a light ground much less is enough.
ImU32 shade(int alpha);
// Once per frame, before anything is drawn: moves the colors on while one palette gives way to another.
void begin_frame();
[[nodiscard]] unsigned version();  // another number whenever the colors have changed

// Fonts: call once before the backend creates the font texture. `configured_ui_font` (a file) replaces the
// embedded Inter when it exists.
void load_fonts(float scale, const std::string& configured_ui_font);
ImFont* ui_font();
ImFont* heading_font();  // small semibold font for section titles (UPPERCASE labels)
ImFont* title_font();    // larger semibold: the window's title, page titles
ImFont* display_font();  // the same, rasterized large (names of blocks drawn as cards)
ImFont* mono_font();     // code
ImFont* icon_font_big(); // icons only, large (activity bar)
ImFont* icon_font_huge();  // icons only, for cards (drawn smaller than it is rasterized)
// Markdown of notes (ADR 0040): the text font bold, italic or both (the UI font when none is found), and
// headings — levels 1..3 bold and larger, 4..6 bold.
ImFont* md_font(bool bold, bool italic);
ImFont* md_heading_font(int level);

// --- the text of the schema ---
// It has one size at zoom 1, whatever the settings and the display ask for: the places and sizes a human gave the blocks are in the units
// of this text, so they fit together at any size of the window's (T-0001). Where that is larger, the schema is shown at a larger zoom.

// How large the text of the window is against that of the schema.
[[nodiscard]] float text_scale();
// Of the schema: how wide a letter is on average, and how high a line with the gap below it.
[[nodiscard]] ImVec2 schema_letter();

// All text to the end of its life is the schema's.
class SchemaText {
 public:
  SchemaText();
  ~SchemaText();
  SchemaText(const SchemaText&) = delete;
  SchemaText& operator=(const SchemaText&) = delete;
};

// Within it the text of the window again: for a menu or a tip over the schema.
class WindowText {
 public:
  WindowText();
  ~WindowText();
  WindowText(const WindowText&) = delete;
  WindowText& operator=(const WindowText&) = delete;
};

}  // namespace kk::gui::theme
