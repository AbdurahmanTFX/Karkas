#include "fixed_step.hpp"

#include <algorithm>
#include <cmath>

namespace fixed_step {

FixedStep::FixedStep(double dt, int most) : dt_(dt), most_(most) {}

int FixedStep::advance(double elapsed) {
  behind_ += std::max(0.0, elapsed);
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
