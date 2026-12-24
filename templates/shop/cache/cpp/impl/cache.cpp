#include "cache.hpp"

#include <chrono>
#include <utility>

namespace cache {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

Cache::Cache(std::size_t limit, double ttl, Clock clock) : limit_(limit), ttl_(ttl), clock_(std::move(clock)) {}

std::optional<Value> Cache::get(const Key& key) {
  const auto it = at_.find(key);
  if (it == at_.end()) return std::nullopt;
  if (over(*it->second)) {
    remove(key);
    return std::nullopt;
  }
  entries_.splice(entries_.begin(), entries_, it->second);
  return it->second->value;
}

void Cache::put(const Key& key, Value value) {
  remove(key);
  if (limit_ == 0) return;
  if (entries_.size() >= limit_) drop_expired();
  if (entries_.size() >= limit_) remove(Key(entries_.back().key));
  entries_.push_front({key, std::move(value), clock_() + ttl_});
  at_[key] = entries_.begin();
}

bool Cache::remove(const Key& key) {
  const auto it = at_.find(key);
  if (it == at_.end()) return false;
  entries_.erase(it->second);
  at_.erase(it);
  return true;
}

std::size_t Cache::size() {
  drop_expired();
  return entries_.size();
}

bool Cache::over(const Entry& e) const { return ttl_ > 0 && clock_() >= e.until; }

void Cache::drop_expired() {
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (over(*it)) {
      at_.erase(it->key);
      it = entries_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace cache
