#include <doctest/doctest.h>

#include <cmath>

#include "kk/gui/dashes.hpp"

using namespace kk;

namespace {

float length_of(const std::vector<ImVec2>& run) {
  float l = 0;
  for (std::size_t i = 1; i < run.size(); ++i) l += std::hypot(run[i].x - run[i - 1].x, run[i].y - run[i - 1].y);
  return l;
}

}  // namespace

TEST_CASE("dashes: every dash has the same length, whatever the length of the line") {
  // A short line and a long one, drawn as many points of unequal spacing (a curve sampled finely).
  for (const float far : {60.0f, 900.0f}) {
    std::vector<ImVec2> pts;
    for (int i = 0; i <= 37; ++i) {
      const float t = static_cast<float>(i) / 37.0f;
      pts.emplace_back(far * t * t, 0.0f);
    }
    const auto runs = gui::dash_runs(pts, 8.0f, 6.0f);
    REQUIRE(runs.size() >= 2);
    for (std::size_t i = 0; i + 1 < runs.size(); ++i) CHECK(length_of(runs[i]) == doctest::Approx(8.0f).epsilon(0.001));
    CHECK(length_of(runs.back()) <= 8.0f + 0.001f);  // the last one ends with the line
    // The gaps are equal too: the start of each dash is 14 further along than the one before.
    CHECK(runs[1].front().x - runs[0].front().x == doctest::Approx(14.0f).epsilon(0.001));
  }
  CHECK(gui::dash_runs({}, 8, 6).empty());
}
