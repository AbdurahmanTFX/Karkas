#pragma once
#include <imgui.h>

#include <array>

namespace kk::gui::theme {

// What the colors of the window are called by: their role, not their look. Surfaces go from the back to the front.
struct Colors {
  ImU32 editor_bg;  // schema and code
  ImU32 header_bg;  // menu bar, icon rail, status bar
  ImU32 side_bg;  // panels
  ImU32 title_bg;  // title rows of the panels
  ImU32 card_bg;  // cards, blocks, popups
  ImU32 card_head;  // title rows of cards and frames, buttons
  ImU32 input_bg;  // text fields
  ImU32 border;
  ImU32 border_strong;
  ImU32 hover;
  ImU32 selected;
  ImU32 text;
  ImU32 text_muted;
  ImU32 text_faint;  // line numbers, what is off
  ImU32 accent;  // main buttons, white text on it
  ImU32 accent_soft;  // what is chosen, focus, links
  ImU32 green;  // good
  ImU32 orange;  // waiting, a warning
  ImU32 yellow;  // agents at work, kept
  ImU32 red;  // wrong
  ImU32 purple;  // drift, shared, the prototype
  ImU32 teal;  // implemented
};

struct Palette {
  const char* key;    // in gui.json
  const char* name;   // in the settings, translated where it is a word
  bool vivid_blocks;  // blocks in the bright hues Karkas had first
  Colors c;
};

// The palettes to choose from (docs/adr/0071), all dark; tests/palette_test.cpp holds them to a readable contrast.
// Those named after a published theme take its surfaces and hues; its text and signal colors are a little lighter
// where they could not be read on a card.
constexpr ImU32 hex(unsigned rgb) { return IM_COL32(rgb >> 16 & 0xFF, rgb >> 8 & 0xFF, rgb & 0xFF, 255); }
inline constexpr std::array<Palette, 7> kPalettes = {{
    // the one Karkas opens with (docs/adr/0071)
    {"quiet", "Blue-grey", false,
     {hex(0x1E2229), hex(0x21262D), hex(0x242A32), hex(0x282E36), hex(0x2D343D), hex(0x343C47), hex(0x1E2229),
      hex(0x343B44), hex(0x4D5662), hex(0x303741), hex(0x2A3D52), hex(0xD0D6DF), hex(0x98A1AD), hex(0x707A87),
      hex(0x3B71B7), hex(0x75B8E6), hex(0x77C08B), hex(0xDFAE68), hex(0xE0C579), hex(0xE37E7C), hex(0xBC99D6), hex(0x6AC1BB)}},
    // the colors Karkas had first (until 1a5a29f)
    {"grey", "Grey (the first one)", true,
     {hex(0x1F1F1F), hex(0x181818), hex(0x181818), hex(0x1F1F1F), hex(0x252526), hex(0x313131), hex(0x313131),
      hex(0x303030), hex(0x505050), hex(0x2A2D2E), hex(0x04395E), hex(0xCCCCCC), hex(0x9D9D9D), hex(0x858585),
      hex(0x0078D4), hex(0x3794FF), hex(0x73C991), hex(0xE69628), hex(0xF0C81E), hex(0xF14C4C), hex(0xB480D7), hex(0x4EC9B0)}},
    // after nordtheme.com
    {"nord", "Nord", false,
     {hex(0x2E3440), hex(0x323947), hex(0x353C4A), hex(0x394150), hex(0x3F4859), hex(0x485265), hex(0x2E3440),
      hex(0x454E60), hex(0x5F6B82), hex(0x414A5B), hex(0x46607A), hex(0xE5E9F0), hex(0xB3BCCB), hex(0x8490A6),
      hex(0x4C6F9C), hex(0x88C0D0), hex(0xA3BE8C), hex(0xDFA083), hex(0xEBCB8B), hex(0xE39AA1), hex(0xC9A5C3), hex(0x8FBCBB)}},
    // after Atom
    {"onedark", "One Dark", false,
     {hex(0x282C34), hex(0x21252B), hex(0x21252B), hex(0x282C34), hex(0x2F343E), hex(0x3A404B), hex(0x1D2025),
      hex(0x353B45), hex(0x515967), hex(0x2C313A), hex(0x354763), hex(0xC3C8D1), hex(0x959DAA), hex(0x6B7382),
      hex(0x3D6CC0), hex(0x61AFEF), hex(0x98C379), hex(0xD8A370), hex(0xE5C07B), hex(0xE88790), hex(0xCF8FE0), hex(0x5FBDC9)}},
    // after primer/primitives
    {"dimmed", "GitHub Dimmed", false,
     {hex(0x22272E), hex(0x1C2128), hex(0x1C2128), hex(0x22272E), hex(0x2D333B), hex(0x373E47), hex(0x181C22),
      hex(0x373E47), hex(0x545D68), hex(0x2B3139), hex(0x2B4468), hex(0xC5D1DE), hex(0x96A2AF), hex(0x768390),
      hex(0x316DCA), hex(0x6CB6FF), hex(0x6BC46D), hex(0xE0925A), hex(0xDAAA3F), hex(0xF47F77), hex(0xB98FF2), hex(0x4FC9D2)}},
    // after Catppuccin Macchiato
    {"macchiato", "Catppuccin", false,
     {hex(0x24273A), hex(0x1E2030), hex(0x1E2030), hex(0x24273A), hex(0x2F3348), hex(0x3A3E55), hex(0x181926),
      hex(0x363A4F), hex(0x5B6078), hex(0x2D3147), hex(0x3D4670), hex(0xCAD3F5), hex(0xA5ADCB), hex(0x8087A2),
      hex(0x4A66B3), hex(0x8AADF4), hex(0xA6DA95), hex(0xF5A97F), hex(0xEED49F), hex(0xED8796), hex(0xC6A0F6), hex(0x8BD5CA)}},
    // after sainnhe/everforest
    {"everforest", "Everforest", false,
     {hex(0x2D353B), hex(0x323B41), hex(0x343F44), hex(0x39454A), hex(0x3D484D), hex(0x475258), hex(0x2A3136),
      hex(0x475258), hex(0x637077), hex(0x414C51), hex(0x3F5A55), hex(0xDDD2B8), hex(0xB0BBB1), hex(0x859289),
      hex(0x3C7570), hex(0x8AC4BC), hex(0xA7C080), hex(0xE69875), hex(0xDBBC7F), hex(0xEE8F90), hex(0xDDA6C0), hex(0x83C092)}},
}};

// The colors drawn now: those of the chosen palette, or between two of them while one gives way to the other
// (theme.cpp). Read them when you draw; what keeps a color takes it again when version() has changed.
inline Colors g_colors = kPalettes[0].c;
inline const ImU32& kEditorBg = g_colors.editor_bg;
inline const ImU32& kHeaderBg = g_colors.header_bg;
inline const ImU32& kMenuBg = g_colors.header_bg;
inline const ImU32& kActivityBg = g_colors.header_bg;
inline const ImU32& kStatusBg = g_colors.header_bg;
inline const ImU32& kSideBg = g_colors.side_bg;
inline const ImU32& kTitleBg = g_colors.title_bg;
inline const ImU32& kCardBg = g_colors.card_bg;
inline const ImU32& kCardHead = g_colors.card_head;
inline const ImU32& kInputBg = g_colors.input_bg;
inline const ImU32& kBorder = g_colors.border;
inline const ImU32& kBorderStrong = g_colors.border_strong;
inline const ImU32& kHover = g_colors.hover;
inline const ImU32& kSelected = g_colors.selected;
inline const ImU32& kText = g_colors.text;
inline const ImU32& kTextMuted = g_colors.text_muted;
inline const ImU32& kTextFaint = g_colors.text_faint;
inline const ImU32& kAccent = g_colors.accent;
inline const ImU32& kAccentSoft = g_colors.accent_soft;
inline const ImU32& kGreen = g_colors.green;
inline const ImU32& kOrange = g_colors.orange;
inline const ImU32& kYellow = g_colors.yellow;
inline const ImU32& kRed = g_colors.red;
inline const ImU32& kPurple = g_colors.purple;
inline const ImU32& kTeal = g_colors.teal;

// A color of the palette under a name of its own ("the prototype is purple"), as ImGui takes it.
class Ink {
 public:
  explicit Ink(const ImU32& c) : c_(&c) {}
  explicit Ink(const ImU32&&) = delete;
  operator ImVec4() const { return ImGui::ColorConvertU32ToFloat4(*c_); }  // NOLINT: stands for the color everywhere

 private:
  const ImU32* c_;
};

}  // namespace kk::gui::theme
