#pragma once
// Turns the uneven time of frames into even steps of a simulation: the same game on a fast and on a slow machine.
//
//   for (int n = steps.advance(seconds_of_the_frame); n > 0; --n) world.step(dt);
//   draw(between(world.before(), world.now(), steps.blend()));

namespace fixed_step {

class FixedStep {
 public:
  // Seconds of a step, std::invalid_argument when they are not more than 0; steps after one frame at most.
  explicit FixedStep(double dt, int most = 5);
  int advance(double elapsed);  // seconds since the last frame; the steps to make now
  double blend() const;         // 0 to 1

 private:
  double dt_;
  int most_;
  double behind_ = 0;  // seconds that are no step yet
};

}  // namespace fixed_step
