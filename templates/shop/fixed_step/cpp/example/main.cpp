// A ball at 2 m/s. The frames are uneven, one is a halt of three seconds; the steps are always 0.1 s.
#include <cstdio>
#include <initializer_list>

#include "fixed_step.hpp"

int main() {
  constexpr double dt = 0.1;
  fixed_step::FixedStep steps(dt, 5);
  double before = 0, now = 0;
  for (const double frame : {0.03, 0.09, 0.25, 0.1, 3.0, 0.05}) {
    const int due = steps.advance(frame);
    for (int n = 0; n < due; ++n) {
      before = now;
      now += 2 * dt;
    }
    std::printf("frame %-4g s  steps %d  ball at %.1f m, drawn at %.2f m\n", frame, due, now, before + (now - before) * steps.blend());
  }
}
