// The palette stays easy on the eyes (docs/adr/0071): not too dark, not too much contrast, no loud colors.
#include <doctest/doctest.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>

#include "theme_colors.hpp"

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

constexpr ImU32 kSurfaces[] = {kEditorBg, kHeaderBg, kSideBg, kTitleBg, kCardBg};
constexpr ImU32 kSignals[] = {kAccentSoft, kGreen, kOrange, kYellow, kRed, kPurple, kTeal};

}  // namespace

TEST_CASE("surfaces are dark grey, not black, and nearly neutral") {
  for (ImU32 s : kSurfaces) {
    CHECK(oklch_of(s).l >= 0.24);
    CHECK(oklch_of(s).l <= 0.34);
    CHECK(oklch_of(s).c <= 0.03);
  }
}

TEST_CASE("text is easy to read on every surface and does not glare") {
  for (ImU32 s : kSurfaces) {
    CHECK(contrast(kText, s) >= 7.0);
    CHECK(contrast(kText, s) <= 12.0);
    CHECK(contrast(kTextMuted, s) >= 4.5);
  }
  CHECK(contrast(kText, kSelected) >= 7.0);
  CHECK(contrast(IM_COL32_WHITE, kAccent) >= 4.5);
}

TEST_CASE("signal colors can be read as text and none of them is loud") {
  for (ImU32 c : kSignals) {
    for (ImU32 s : kSurfaces) CHECK(contrast(c, s) >= 4.4);
    CHECK(oklch_of(c).c <= 0.13);
  }
  CHECK(oklch_of(kAccent).c <= 0.13);
}
