#include <doctest/doctest.h>

#include <cmath>
#include <initializer_list>
#include <stdexcept>

#include "coordinates.hpp"

using coordinates::flip_y, coordinates::from_share, coordinates::Size, coordinates::to_share;

namespace {

struct Pixel {
  int x, y;
  bool operator==(const Pixel&) const = default;
};
struct Point {
  float x, y;
  bool operator==(const Point&) const = default;
};
struct Vector {
  double x, y;
  bool operator==(const Vector&) const = default;
};

}  // namespace

TEST_CASE("coordinates.G1 the lower border becomes the upper one") {
  CHECK(flip_y(Pixel{3, 0}, 100) == Pixel{3, 100});
  CHECK(flip_y(Pixel{3, 100}, 100) == Pixel{3, 0});
  CHECK(flip_y(Point{-7, 30}, 100) == Point{-7, 70});
  CHECK(flip_y(Vector{0, 130}, 100) == Vector{0, -30});  // outside stays outside
}

TEST_CASE("coordinates.G2 flipped twice it is where it was") {
  for (const Point place : {Point{0, 0}, Point{5, 12.5f}, Point{-1, 90}}) CHECK(flip_y(flip_y(place, 64), 64) == place);
}

TEST_CASE("coordinates.G3 the corners are 0 and 1 in a picture of any size") {
  for (const Size size : {Size{800, 600}, Size{3, 0.5}}) {
    CHECK(to_share(Vector{0, 0}, size) == Vector{0, 0});
    CHECK(to_share(Vector{size.width, size.height}, size) == Vector{1, 1});
  }
  CHECK(to_share(Point{200, 450}, {800, 600}) == Point{0.25f, 0.75f});
}

TEST_CASE("coordinates.G4 the place comes back") {
  CHECK(from_share(to_share(Point{300, 90}, {400, 120}), {400, 120}) == Point{300, 90});
}

TEST_CASE("coordinates.G4 the same part of another picture") {
  CHECK(from_share(to_share(Vector{600, 150}, {800, 600}), {160, 120}) == Vector{120, 30});
}

TEST_CASE("coordinates.G5 a picture without a size is an error") {
  for (const Size size : {Size{0, 10}, Size{10, 0}, Size{-1, 10}, Size{10, -1}, Size{std::nan(""), 10}}) {
    CHECK_THROWS_AS(to_share(Point{1, 1}, size), std::invalid_argument);
    CHECK_THROWS_AS(from_share(Point{1, 1}, size), std::invalid_argument);
  }
}
