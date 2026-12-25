#include <doctest/doctest.h>

#include <vector>

#include "kk/agents/trial_figures.hpp"

using namespace kk::agents;
using doctest::Approx;

TEST_CASE("trial: the median") {
  CHECK(median({}) == Approx(0));
  CHECK(median({3, 1, 2}) == Approx(2));
  CHECK(median({4, 1, 2, 3}) == Approx(2.5));
}

TEST_CASE("trial: signed ranks are exact, with ties and without") {
  // Counted over all signs by hand and by scipy.stats.wilcoxon.
  CHECK(signed_ranks({1, 2, 3, 4, 5, 6}) == Approx(0.03125));
  CHECK(signed_ranks({-1, 2, 3, 4, 5, 6}) == Approx(0.0625));
  CHECK(signed_ranks({1, 1, -1, 2, 2, 3, 0}) == Approx(0.125));
  CHECK(signed_ranks({0.5, -0.4, 0.3, -0.2, 0.1}) == Approx(0.8125));
  CHECK(signed_ranks({-3, -2.5, -2, 1, -1.5, -4, -0.2, -0.9}) == Approx(0.0390625));
  CHECK(signed_ranks({0, 0}) == Approx(1));
  CHECK(signed_ranks({}) == Approx(1));
}

TEST_CASE("trial: an interval holds the mean, narrows with the level and is the same for the same seed") {
  const std::vector<double> v = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  const auto a = mean_interval(v, 0.95, 7), b = mean_interval(v, 0.95, 7), c = mean_interval(v, 0.80, 7);
  CHECK(a.value == Approx(5.5));
  CHECK(a.low == b.low);
  CHECK(a.high == b.high);
  // The mean of ten samples has a standard error of 0.908: 1.96 of it on each side.
  CHECK(a.low == Approx(5.5 - 1.78).epsilon(0.03));
  CHECK(a.high == Approx(5.5 + 1.78).epsilon(0.03));
  CHECK(c.low > a.low);
  CHECK(c.high < a.high);
  const auto same = mean_interval({2, 2, 2}, 0.95, 1);
  CHECK(same.low == Approx(2));
  CHECK(same.high == Approx(2));
  CHECK(mean_interval({}, 0.95, 1).value == Approx(0));
}

TEST_CASE("trial: half and double cancel out in a mean of ratios") {
  const auto r = ratio_interval({0.5, 2, 1}, 0.95, 1);
  CHECK(r.value == Approx(1));
  CHECK(r.low >= 0.5);
  CHECK(r.high <= 2);
  CHECK(ratio_interval({0.5, 0.5, 0}, 0.95, 1).value == Approx(0.5));  // a ratio of nothing says nothing
  CHECK(ratio_interval({}, 0.95, 1).value == Approx(0));
}
