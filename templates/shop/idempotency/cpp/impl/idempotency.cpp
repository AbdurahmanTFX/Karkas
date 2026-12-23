#include "idempotency.hpp"

#include <chrono>
#include <utility>

namespace idempotency {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

Idempotency::Idempotency(double ttl, Clock clock) : ttl_(ttl), clock_(std::move(clock)) {}

Result Idempotency::run(const std::string& key, const std::string& request, const std::function<std::optional<Answer>()>& call) {
  forget();
  if (const auto it = kept_.find(key); it != kept_.end()) {
    if (it->second.request != request) return {How::conflict, {}};
    return {How::again, it->second.answer};
  }
  auto answer = call();
  if (!answer) return {How::failed, {}};
  kept_[key] = {request, *answer, clock_() + ttl_};
  return {How::ran, std::move(*answer)};
}

std::size_t Idempotency::size() {
  forget();
  return kept_.size();
}

void Idempotency::forget() {
  const double now = clock_();
  std::erase_if(kept_, [&](const auto& k) { return now >= k.second.until; });
}

}  // namespace idempotency
