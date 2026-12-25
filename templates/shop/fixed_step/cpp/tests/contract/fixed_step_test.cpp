#include <doctest/doctest.h>

#include "fixed_step.hpp"

using fixed_step::FixedStep;

TEST_CASE("fixed_step.G1 the steps keep up with the time") {
  FixedStep s(0.01);
  double time = 0;
  int steps = 0;
  for (int frame = 0; frame < 1000; ++frame) {
    const double elapsed = 0.001 * ((frame * 7) % 40);  // 0 to 39 ms
    time += elapsed;
    steps += s.advance(elapsed);
    CHECK(steps * 0.01 <= time + 1e-9);
    CHECK((steps + 1) * 0.01 > time - 1e-9);
  }
  CHECK(steps > 1900);
}

TEST_CASE("fixed_step.G1 short frames add up to a step") {
  FixedStep s(0.25);
  int due[4];
  for (int& n : due) n = s.advance(0.125);
  CHECK(due[0] == 0);
  CHECK(due[1] == 1);
  CHECK(due[2] == 0);
  CHECK(due[3] == 1);
  CHECK(s.advance(0.75) == 3);
}

TEST_CASE("fixed_step.G1 a clock that goes back is no time") {
  FixedStep s(0.25);
  s.advance(0.125);
  CHECK(s.advance(-100) == 0);
  CHECK(s.advance(0.125) == 1);
}

TEST_CASE("fixed_step.G2 after a long halt no more than the limit") {
  FixedStep s(0.25);
  CHECK(s.advance(1.25) == 5);
  CHECK(s.advance(60) == 5);
  CHECK(s.blend() == 0);
  CHECK(s.advance(0.25) == 1);  // the rest is dropped
  FixedStep two(0.25, 2);
  CHECK(two.advance(0.75) == 2);
}

TEST_CASE("fixed_step.G3 the blend says how much of the next step has passed") {
  FixedStep s(0.25);
  CHECK(s.blend() == 0);
  s.advance(0.3125);
  CHECK(s.blend() == 0.25);
  s.advance(0.125);
  CHECK(s.blend() == 0.75);
}
