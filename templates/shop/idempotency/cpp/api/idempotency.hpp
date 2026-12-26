#pragma once
// Runs a request once for its key and gives the first answer to those that come again. No locks.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace idempotency {

using Clock = std::function<double()>;  // seconds

double steady_seconds();

enum class How { ran, again, conflict, failed };

template <class Answer>
struct Result {
  How how;
  std::optional<Answer> answer;  // of the call, or of the one before; nothing for a conflict and a failure
};

// Answer: any type that can be copied.
template <class Answer>
class Idempotency {
 public:
  // An answer is kept for `ttl` seconds.
  explicit Idempotency(double ttl, Clock clock = steady_seconds) : ttl_(ttl), clock_(std::move(clock)) {}

  // `request` tells two requests apart (its text or a hash of it). call() answers nothing when it failed.
  Result<Answer> run(const std::string& key, const std::string& request, const std::function<std::optional<Answer>()>& call) {
    forget();
    if (const auto it = kept_.find(key); it != kept_.end()) {
      if (it->second.request != request) return {How::conflict, std::nullopt};
      return {How::again, it->second.answer};
    }
    auto answer = call();
    if (!answer) return {How::failed, std::nullopt};
    kept_.insert_or_assign(key, Kept{request, *answer, clock_() + ttl_});
    return {How::ran, std::move(answer)};
  }

  // Answers that are kept.
  std::size_t size() {
    forget();
    return kept_.size();
  }

 private:
  struct Kept {
    std::string request;
    Answer answer;
    double until;
  };

  void forget() {
    const double now = clock_();
    std::erase_if(kept_, [&](const auto& k) { return now >= k.second.until; });
  }

  double ttl_;
  Clock clock_;
  std::unordered_map<std::string, Kept> kept_;
};

}  // namespace idempotency
