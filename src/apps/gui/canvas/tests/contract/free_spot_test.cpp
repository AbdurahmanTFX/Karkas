#include <doctest/doctest.h>

#include "kk/gui/free_spot.hpp"

using namespace kk;

TEST_CASE("free spot: a new block of the sketch does not go on top of another block") {
  const gui::CanvasBox view{{0, 0}, {1000, 800}};
  const ImVec2 size(230, 100);
  // Nothing there: the middle of the view.
  auto p = gui::free_spot(ImVec2(500, 400), size, {}, view, 20);
  CHECK(p.x == doctest::Approx(500 - 115));
  CHECK(p.y == doctest::Approx(400 - 50));
  // A block at the middle: the nearest place next to it, inside the view, with a gap.
  const std::vector<gui::CanvasBox> taken = {{{400, 350}, {600, 450}}};
  p = gui::free_spot(ImVec2(500, 400), size, taken, view, 20);
  const gui::CanvasBox got{p, {p.x + size.x, p.y + size.y}};
  CHECK_FALSE(gui::overlaps(got, taken[0], 10));
  CHECK(got.min.x >= 0.0f);
  CHECK(got.min.y >= 0.0f);
  CHECK(got.max.x <= 1000.0f);
  CHECK(got.max.y <= 800.0f);
  CHECK(std::abs(p.y + 50 - 400) + std::abs(p.x + 115 - 500) < 300.0f);
  // The view is full: the middle all the same.
  p = gui::free_spot(ImVec2(500, 400), size, {{{-10, -10}, {1010, 810}}}, view, 20);
  CHECK(p.x == doctest::Approx(385));
  CHECK(p.y == doctest::Approx(350));
}
