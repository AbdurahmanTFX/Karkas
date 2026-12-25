// Where a block of the library comes that is let go over the schema (docs/adr/0108).
#include "drop_spot.hpp"

#include <doctest/doctest.h>

using namespace kk::gui;

namespace {

const std::vector<DropBox> kLevel = {
    {.id = "app", .group = false, .box = {ImVec2(0, 0), ImVec2(200, 100)}},
    {.id = "net", .group = true, .box = {ImVec2(400, 0), ImVec2(600, 100)}},
    {.id = "store.disk", .group = false, .box = {ImVec2(0, 400), ImVec2(200, 500)}},
};
const ImVec2 kSize(220, 100);
const Box kView = {ImVec2(-1000, -1000), ImVec2(2000, 2000)};

bool free_of(const DropSpot& s, const Box& b) {
  return s.at.x >= b.b.x || s.at.x + kSize.x <= b.a.x || s.at.y >= b.b.y || s.at.y + kSize.y <= b.a.y;
}

}  // namespace

TEST_CASE("drop spot: on the empty place of a level the block comes there, into the group of the level") {
  auto s = drop_spot(kLevel, "", "", ImVec2(900, 300), kSize, kView);
  CHECK(s.into.empty());
  CHECK(s.user.empty());
  CHECK(s.unit.empty());
  CHECK(s.here);
  CHECK(s.at.x == doctest::Approx(900 - 110));
  CHECK(s.at.y == doctest::Approx(300 - 50));
  CHECK(drop_spot({}, "core", "", ImVec2(0, 0), kSize, kView).into == "core");
  // Close to a block it does not cover it.
  s = drop_spot(kLevel, "", "", ImVec2(230, 50), kSize, kView);
  CHECK(s.user.empty());
  for (const auto& b : kLevel) CHECK_MESSAGE(free_of(s, b.box), b.id);
}

TEST_CASE("drop spot: the block comes where it is seen, as long as there is room") {
  const Box view = {ImVec2(-50, -20), ImVec2(650, 700)};
  auto s = drop_spot(kLevel, "", "", ImVec2(300, 20), kSize, view);  // above the blocks it would be nearer
  CHECK(s.at.y >= view.a.y);
  CHECK(s.at.x >= view.a.x);
  CHECK(s.at.y + kSize.y <= view.b.y);
  for (const auto& b : kLevel) CHECK_MESSAGE(free_of(s, b.box), b.id);
  // No room there: farther away, but never over another block.
  s = drop_spot(kLevel, "", "", ImVec2(300, 20), kSize, {ImVec2(-10, -10), ImVec2(610, 110)});
  for (const auto& b : kLevel) CHECK_MESSAGE(free_of(s, b.box), b.id);
}

TEST_CASE("drop spot: on a group it comes into the group, on a block that block calls it") {
  auto s = drop_spot(kLevel, "", "", ImVec2(500, 50), kSize, kView);
  CHECK(s.into == "net");
  CHECK(s.unit == "net");
  CHECK(s.user.empty());
  CHECK_FALSE(s.here);  // inside a closed group, this level does not show it

  s = drop_spot(kLevel, "", "", ImVec2(100, 50), kSize, kView);
  CHECK(s.user == "app");
  CHECK(s.unit == "app");
  CHECK(s.into.empty());
  CHECK(s.here);
  for (const auto& b : kLevel) CHECK_MESSAGE(free_of(s, b.box), b.id);
}

TEST_CASE("drop spot: inside a group opened in place it comes into that group") {
  auto s = drop_spot(kLevel, "", "store", ImVec2(300, 450), kSize, kView);
  CHECK(s.into == "store");
  CHECK(s.user.empty());
  CHECK(s.here);
  s = drop_spot(kLevel, "", "store", ImVec2(100, 450), kSize, kView);
  CHECK(s.user == "store.disk");
  CHECK(s.into == "store");  // beside the block that calls it
}
