// The palettes can be read, and the one Karkas opens with stays easy on the eyes (docs/adr/0071).
#include <doctest/doctest.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>

#include "kk/gui/theme_colors.hpp"

using namespace kk::gui::theme;

namespace {

double linear(ImU32 c, int shift) {
  double v = static_cast<double>((c >> shift) & 0xFF) / 255.0;
  return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double luminance(ImU32 c) {
  return 0.2126 * linear(c, IM_COL32_R_SHIFT) + 0.7152 * linear(c, IM_COL32_G_SHIFT) + 0.0722 * linear(c, IM_COL32_B_SHIFT);
}

// WCAG 2 contrast ratio, 1..21.
double contrast(ImU32 a, ImU32 b) {
  double x = luminance(a), y = luminance(b);
  if (x < y) std::swap(x, y);
  return (x + 0.05) / (y + 0.05);
}

struct Lch {
  double l, c;
};
Lch oklch_of(ImU32 k) {
  const double r = linear(k, IM_COL32_R_SHIFT), g = linear(k, IM_COL32_G_SHIFT), b = linear(k, IM_COL32_B_SHIFT);
  const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459945 * b);
  const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
  const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
  return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
          std::hypot(1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s)};
}

std::array<ImU32, 5> surfaces(const Colors& c) { return {c.editor_bg, c.header_bg, c.side_bg, c.title_bg, c.card_bg}; }
std::array<ImU32, 7> signals(const Colors& c) { return {c.accent_soft, c.green, c.orange, c.yellow, c.red, c.purple, c.teal}; }

}  // namespace

TEST_CASE("every palette has a key of its own, and the first one is the quiet one") {
  std::set<std::string> keys, names;
  for (const auto& p : kPalettes) {
    CHECK(keys.insert(p.key).second);
    CHECK(names.insert(p.name).second);
  }
  CHECK(std::string(kPalettes[0].key) == "quiet");
  CHECK(keys.contains("grey"));  // the colors Karkas had first
  CHECK(kEditorBg == kPalettes[0].dark.editor_bg);  // what is drawn before one is chosen
}

TEST_CASE("text can be read on every surface of every palette, dark and light") {
  for (const auto& p : kPalettes) {
    for (const Colors* v : {&p.dark, &p.light}) {
      const bool light = v == &p.light;
      const Colors& c = *v;
      CAPTURE(p.key);
      CAPTURE(light);
      for (ImU32 s : surfaces(c)) {
        CHECK(contrast(c.text, s) >= 6.0);
        CHECK(contrast(c.text, s) <= (light ? 16.0 : 12.0));
        CHECK(contrast(c.text_muted, s) >= 4.5);
        for (ImU32 k : signals(c)) CHECK(contrast(k, s) >= (light ? 4.5 : 4.0));
      }
      CHECK(contrast(c.text, c.card_head) >= 5.0);
      CHECK(contrast(c.text, c.selected) >= 4.5);
      CHECK(contrast(IM_COL32_WHITE, c.accent) >= 4.5);
      CHECK(c.lift == (light ? IM_COL32_BLACK : IM_COL32_WHITE));
    }
  }
}

TEST_CASE("the surfaces of a palette are dark or light, and can be told apart") {
  for (const auto& p : kPalettes) {
    CAPTURE(p.key);
    for (ImU32 s : surfaces(p.dark)) CHECK(oklch_of(s).l <= 0.41);
    for (ImU32 s : surfaces(p.light)) CHECK(oklch_of(s).l >= 0.90);
    // A card is nearer to the light than what it lies on; its title row and the strong edge stand out from it.
    CHECK(oklch_of(p.dark.card_bg).l > oklch_of(p.dark.editor_bg).l);
    CHECK(oklch_of(p.dark.card_head).l > oklch_of(p.dark.card_bg).l);
    CHECK(oklch_of(p.dark.border_strong).l > oklch_of(p.dark.border).l);
    CHECK(oklch_of(p.light.card_bg).l >= oklch_of(p.light.editor_bg).l);
    CHECK(oklch_of(p.light.card_head).l < oklch_of(p.light.card_bg).l);
    CHECK(oklch_of(p.light.border_strong).l < oklch_of(p.light.border).l);
    for (const Colors* c : {&p.dark, &p.light}) {
      CHECK(c->side_bg != c->editor_bg);
      CHECK(c->hover != c->side_bg);
    }
  }
}

TEST_CASE("the palette Karkas opens with stays easy on the eyes") {
  const Colors& c = kPalettes[0].dark;
  for (ImU32 s : surfaces(c)) {  // dark grey, not black, nearly neutral
    CHECK(oklch_of(s).l >= 0.24);
    CHECK(oklch_of(s).l <= 0.34);
    CHECK(oklch_of(s).c <= 0.03);
    CHECK(contrast(c.text, s) >= 7.0);
    for (ImU32 k : signals(c)) CHECK(contrast(k, s) >= 4.4);
  }
  CHECK(contrast(c.text, c.selected) >= 7.0);
  for (ImU32 k : signals(c)) CHECK(oklch_of(k).c <= 0.13);  // none of them is loud
  CHECK(oklch_of(c.accent).c <= 0.13);
}
