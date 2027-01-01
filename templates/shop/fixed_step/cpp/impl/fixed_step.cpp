#include "fixed_step.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace fixed_step {

FixedStep::FixedStep(double dt, int most) : dt_(dt), most_(most) {
  if (!(dt > 0)) throw std::invalid_argument("a step takes more than 0 seconds");
  if (most < 1) throw std::invalid_argument("a frame has at least 1 step");
}

int FixedStep::advance(double elapsed) {
  behind_ += std::max(0.0, elapsed);  // no number is no time
  const double steps = std::floor(behind_ / dt_);
  if (steps > most_) {
    behind_ = 0;
    return most_;
  }
  behind_ = std::max(0.0, behind_ - steps * dt_);
  return static_cast<int>(steps);
}

double FixedStep::blend() const { return behind_ / dt_; }

}  // namespace fixed_step
