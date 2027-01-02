#include <doctest/doctest.h>

#include <cstddef>
#include <vector>

#include "kk/gui/folder_map.hpp"

using namespace kk;

namespace {

float area_of(const gui::CanvasBox& b) { return (b.max.x - b.min.x) * (b.max.y - b.min.y); }

}  // namespace

TEST_CASE("folder map: the tiles cover the whole area, none lies over another, each as large as its lines (ADR 0124)") {
  const gui::CanvasBox area{{10, 20}, {810, 620}};
  const std::vector<double> sizes = {600, 6000, 100, 3000, 400, 2000};
  const auto tiles = gui::folder_tiles(sizes, area);
  REQUIRE(tiles.size() == sizes.size());
  float sum = 0;
  for (std::size_t i = 0; i < tiles.size(); ++i) {
    CHECK(area_of(tiles[i]) == doctest::Approx(480000.0 * sizes[i] / 12100).epsilon(0.01));
    CHECK(tiles[i].min.x >= area.min.x - 0.01f);
    CHECK(tiles[i].min.y >= area.min.y - 0.01f);
    CHECK(tiles[i].max.x <= area.max.x + 0.01f);
    CHECK(tiles[i].max.y <= area.max.y + 0.01f);
    sum += area_of(tiles[i]);
    const float w = tiles[i].max.x - tiles[i].min.x;
    const float h = tiles[i].max.y - tiles[i].min.y;
    CHECK(w / h < 6.0f);  // a name fits in
    CHECK(h / w < 6.0f);
    for (std::size_t j = i + 1; j < tiles.size(); ++j) {
      const float across = std::min(tiles[i].max.x, tiles[j].max.x) - std::max(tiles[i].min.x, tiles[j].min.x);
      const float down = std::min(tiles[i].max.y, tiles[j].max.y) - std::max(tiles[i].min.y, tiles[j].min.y);
      CHECK((across < 0.5f || down < 0.5f));
    }
  }
  CHECK(sum == doctest::Approx(480000.0).epsilon(0.01));
}

TEST_CASE("folder map: no folder, one folder, a folder without a line and no room (ADR 0124)") {
  const gui::CanvasBox area{{0, 0}, {300, 200}};
  CHECK(gui::folder_tiles({}, area).empty());
  const auto one = gui::folder_tiles({5}, area);
  REQUIRE(one.size() == 1);
  CHECK(area_of(one[0]) == doctest::Approx(60000.0));
  const auto empty = gui::folder_tiles({0, 1000}, area);
  REQUIRE(empty.size() == 2);
  CHECK(area_of(empty[0]) > 50.0f);  // it can still be pointed at
  CHECK(area_of(empty[1]) > 50000.0f);
  const auto nothing = gui::folder_tiles({1, 2}, {{5, 5}, {5, 5}});
  REQUIRE(nothing.size() == 2);
  CHECK(area_of(nothing[0]) == 0.0f);
}
