#pragma once
// Makes a failed call again, with growing waits, until it works or no attempt is left.
#include <functional>
#include <string>

namespace retry {

// What one call answers.
struct Attempt {
  bool ok = false;
  std::string error;
  bool final = false;  // trying again would not help
};

struct Outcome {
  bool ok = false;
  int attempts = 0;
  std::string error;  // of the last attempt
};

void sleep_seconds(double seconds);
double random_share();  // 0 to 1

struct Options {
  int attempts = 5;
  double first = 0.1;   // seconds before the second attempt; then twice as long each time
  double longest = 10;  // seconds
  std::function<void(double)> sleep = sleep_seconds;
  std::function<double()> chance = random_share;
};

Outcome retry(const std::function<Attempt()>& call, const Options& options = {});

}  // namespace retry
