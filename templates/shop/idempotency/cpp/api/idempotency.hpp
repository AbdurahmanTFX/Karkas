#pragma once
// Runs a request once for its key and gives the first answer to those that come again. No locks.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

namespace idempotency {

using Clock = std::function<double()>;  // seconds
using Answer = std::string;             // put the type of your project here

double steady_seconds();

enum class How { ran, again, conflict, failed };

struct Result {
  How how;
  Answer answer;  // of the call, or of the one before; empty for a conflict and a failure
};

class Idempotency {
 public:
  // An answer is kept for `ttl` seconds.
  explicit Idempotency(double ttl, Clock clock = steady_seconds);

  // `request` tells two requests apart (its text or a hash of it). call() answers nothing when it failed.
  Result run(const std::string& key, const std::string& request, const std::function<std::optional<Answer>()>& call);
  std::size_t size();  // answers that are kept

 private:
  struct Kept {
    std::string request;
    Answer answer;
    double until;
  };
  void forget();

  double ttl_;
  Clock clock_;
  std::unordered_map<std::string, Kept> kept_;
};

}  // namespace idempotency
