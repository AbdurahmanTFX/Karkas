#include <doctest/doctest.h>

#include "kk/gui/dialog_fit.hpp"

using namespace kk;

TEST_CASE("dialog fit: a dialog is never larger than the window it opens in") {
  // The preview of a change (42 x 30 em) at scale 1.5 (24 px) on a 1024 x 600 window: it fits now.
  const ImVec2 work(1024, 560);
  auto s = gui::fit_dialog(ImVec2(42 * 24, 30 * 24), work);
  CHECK(s.x == doctest::Approx(1024 * gui::kDialogShare));
  CHECK(s.y == doctest::Approx(560 * gui::kDialogShare));
  // What fits stays as it is; a zero axis is left to the content.
  auto small = gui::fit_dialog(ImVec2(480, 0), work);
  CHECK(small.x == 480.0f);
  CHECK(small.y == 0.0f);
}

TEST_CASE("dialog fit: a dialog moved or left outside comes back onto the window") {
  const ImVec2 wp(0, 30);
  const ImVec2 ws(1000, 600);
  auto p = gui::keep_on(ImVec2(900, -50), ImVec2(300, 200), wp, ws);
  CHECK(p.x == 700.0f);
  CHECK(p.y == 30.0f);
  // Larger than the window: its top-left corner stays in, so its title can be dragged.
  auto big = gui::keep_on(ImVec2(-100, 500), ImVec2(1200, 900), wp, ws);
  CHECK(big.x == 0.0f);
  CHECK(big.y == 30.0f);
  // Inside: unchanged.
  auto in = gui::keep_on(ImVec2(100, 100), ImVec2(300, 200), wp, ws);
  CHECK(in.x == 100.0f);
  CHECK(in.y == 100.0f);
}
