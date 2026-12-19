#include <doctest/doctest.h>

#include <initializer_list>

#include "kk/gui/pace.hpp"

using kk::gui::FramePace;

TEST_CASE("pace: frames drawn faster than the display wait for its rate, and keep its beat") {
  FramePace p(100);  // 10 ms
  CHECK(p.after_frame(5.000) == doctest::Approx(0.0));    // the first one goes out at once
  CHECK(p.after_frame(5.002) == doctest::Approx(0.008));  // 2 ms of work, shown at 5.010
  CHECK(p.after_frame(5.013) == doctest::Approx(0.007));  // shown at 5.020, not 10 ms after the work
}

TEST_CASE("pace: a late frame does not wait, and nothing is caught up after a pause") {
  FramePace p(100);
  (void)p.after_frame(1.0);
  CHECK(p.after_frame(1.5) == doctest::Approx(0.0));
  CHECK(p.after_frame(1.501) == doctest::Approx(0.009));
}

TEST_CASE("pace: a display that does not say its rate counts as 60 Hz") {
  for (const double hz : {0.0, -1.0}) {
    FramePace p(hz);
    (void)p.after_frame(0.0);
    CHECK(p.after_frame(0.0) == doctest::Approx(1.0 / 60));
  }
}

TEST_CASE("pace: the compositor's answer to a frame is no reason for the next one, news always is") {
  CHECK_FALSE(kk::gui::worth_a_frame(false, 0.004));
  CHECK_FALSE(kk::gui::worth_a_frame(false, 0.03));
  CHECK(kk::gui::worth_a_frame(true, 0.004));
  CHECK(kk::gui::worth_a_frame(false, 0.5));
}
