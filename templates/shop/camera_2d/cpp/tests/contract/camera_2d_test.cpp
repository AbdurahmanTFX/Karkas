#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>

#include "camera_2d.hpp"

using camera_2d::Camera2D;
using camera_2d::Level;
using camera_2d::Mode;
using camera_2d::Vec2;

namespace {

double far(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

bool at(Vec2 a, double x, double y) { return far(a, {x, y}) <= 1e-9; }

struct Point {  // as the drawing libraries have it
  float x, y;
};

}  // namespace

TEST_CASE("camera_2d.G1 rigid keeps the player in the middle") {
  Camera2D c;
  CHECK(at(c.update({3, 4}, 0.016), 3, 4));
  CHECK(at(c.update({500, -20}, 0.016), 500, -20));
  CHECK(at(c.update({500.5, 900}, 0.016), 500.5, 900));
  const auto same = c.update(Point{8, 9}, 0.016);
  static_assert(std::is_same_v<decltype(same), const Point>);
  CHECK(same.x == 8);
  CHECK(same.y == 9);
  Camera2D other({.mode = Mode::smooth});
  other.set_mode(Mode::rigid);
  CHECK(at(other.update({7, 8}, 0.016), 7, 8));
}

TEST_CASE("camera_2d.G1 the first picture is on the player in any mode") {
  for (const auto mode : {Mode::rigid, Mode::lag, Mode::smooth}) {
    Camera2D c({.mode = mode, .speed = 100, .half_life = 0.1});
    CHECK(at(c.update({300, 70}, 0.1), 300, 70));
    CHECK(at(c.update({320, 70}, 0.1), mode == Mode::rigid ? 320 : 310, 70));  // and goes on from there
  }
}

TEST_CASE("camera_2d.G2 lag is never further behind than the limit") {
  Camera2D c({.mode = Mode::lag, .lag = 50, .speed = 100});
  c.update({0, 0}, 0.1);
  double most = 0;
  for (int i = 1; i < 60; ++i) {
    const Vec2 player{30.0 * i, 40.0 * i};  // 500 a second, five times as fast as the camera
    const double behind = far(c.update(player, 0.1), player);
    most = std::max(most, behind);
    CHECK(behind <= 50 + 1e-9);
  }
  CHECK(most == doctest::Approx(50));
  CHECK(at(c.update({1800, 2400}, 0.1), 1770, 2360));  // behind, on the way of the player
}

TEST_CASE("camera_2d.G2 lag catches up when the player stands") {
  Camera2D c({.mode = Mode::lag, .lag = 50, .speed = 100});
  c.update({0, 0}, 0.1);
  CHECK(at(c.update({40, 0}, 0.1), 10, 0));
  CHECK(at(c.update({40, 0}, 0.1), 20, 0));
  CHECK(at(c.update({40, 0}, 0), 20, 0));
  CHECK(at(c.update({40, 0}, -1), 20, 0));  // a clock that goes back is no time
  CHECK(at(c.update({40, 0}, 0.15), 35, 0));
  CHECK(at(c.update({40, 0}, 0.1), 40, 0));
  CHECK(at(c.update({40, 0}, 0.1), 40, 0));
}

TEST_CASE("camera_2d.G3 smooth comes nearer and never passes the player") {
  Camera2D c({.mode = Mode::smooth, .half_life = 0.2});
  c.update({0, 0}, 0.1);
  double before = 0;
  for (int i = 0; i < 40; ++i) {
    const auto now = c.update({100, 50}, i % 2 == 1 ? 0.05 : 0.3);
    CHECK(now.x > before);
    CHECK(now.x < 100);
    CHECK(now.y == doctest::Approx(now.x / 2));
    before = now.x;
  }
  CHECK(before > 99.9);
  CHECK(c.update({100, 50}, 1e6).x <= 100);
  CHECK_THROWS_AS(Camera2D({.half_life = 0}), std::invalid_argument);
}

TEST_CASE("camera_2d.G3 smooth goes the same way at any frame rate") {
  Camera2D slow({.mode = Mode::smooth, .half_life = 0.2});
  Camera2D fast({.mode = Mode::smooth, .half_life = 0.2});
  slow.update({0, 0}, 0.1);
  fast.update({0, 0}, 0.1);
  CHECK(at(slow.update({100, 0}, 0.2), 50, 0));  // half of the way in its half life
  Vec2 step;
  for (int i = 0; i < 20; ++i) step = fast.update({100, 0}, 0.01);
  CHECK(at(step, 50, 0));
}

TEST_CASE("camera_2d.G4 a new mode moves the picture without a jump") {
  const Mode pairs[][2] = {{Mode::smooth, Mode::rigid}, {Mode::smooth, Mode::lag}, {Mode::lag, Mode::rigid}, {Mode::rigid, Mode::smooth}};
  for (const auto& [first, second] : pairs) {
    Camera2D c({.mode = first, .lag = 60, .speed = 10, .half_life = 10, .change = 0.5});
    c.update({0, 0}, 0.01);
    auto place = c.update({50, 0}, 0.01);
    const double behind = 50 - place.x;
    c.set_mode(second);
    for (int i = 0; i < 60; ++i) {
      const auto now = c.update({50, 0}, 0.01);
      CHECK(far(now, place) <= behind * 0.01 / 0.5 + 10 * 0.01 + 1e-9);
      CHECK(now.x >= place.x - 1e-9);
      place = now;
    }
  }
}

TEST_CASE("camera_2d.G4 after the change the new mode is there") {
  Camera2D c({.mode = Mode::smooth, .half_life = 10, .change = 0.5});
  c.update({0, 0}, 0.1);
  const double start = c.update({100, 60}, 0.1).x;
  c.set_mode(Mode::rigid);
  const auto half = c.update({100, 60}, 0.25);
  CHECK(half.x == doctest::Approx(100 - (100 - start) / 2));
  CHECK(half.y == doctest::Approx(half.x * 0.6));
  CHECK(at(c.update({100, 60}, 0.25), 100, 60));
  CHECK(at(c.update({180, 5}, 0.01), 180, 5));
  c.set_mode(Mode::rigid);  // the mode it is in already changes nothing
  CHECK(at(c.update({300, 5}, 0.01), 300, 5));
  Camera2D at_once({.mode = Mode::smooth, .half_life = 10, .change = 0});
  at_once.update({0, 0}, 0.1);
  at_once.set_mode(Mode::rigid);
  CHECK(at(at_once.update({100, 0}, 0.01), 100, 0));
}

TEST_CASE("camera_2d.G5 the picture never leaves the level") {
  Camera2D c({.view = {200, 100}});
  c.set_bounds(Level{0, 0, 1000, 400});
  CHECK(at(c.update({10, 390}, 0.01), 100, 350));
  CHECK(at(c.update({990, 20}, 0.01), 900, 50));
  CHECK(at(c.update({500, 200}, 0.01), 500, 200));
  const auto same = c.update(Point{10, 390}, 0.01);
  CHECK(same.x == 100);
  CHECK(same.y == 350);
  c.set_bounds(std::nullopt);
  CHECK(at(c.update({10, 390}, 0.01), 10, 390));
  CHECK_THROWS_AS(c.set_bounds(Level{10, 0, 0, 10}), std::invalid_argument);
  CHECK_THROWS_AS(c.set_bounds(Level{0, 10, 10, 0}), std::invalid_argument);
}

TEST_CASE("camera_2d.G5 a small level is in the middle") {
  Camera2D c({.view = {200, 100}});
  c.set_bounds(Level{0, 0, 120, 400});
  CHECK(at(c.update({10, 200}, 0.01), 60, 200));
  c.set_bounds(Level{7, 9, 7, 9});  // a level of one point
  CHECK(at(c.update({500, 200}, 0.01), 7, 9));
  c.set_bounds(Level{0, 20, 1000, 80});
  CHECK(at(c.update({500, 200}, 0.01), 500, 50));
}
