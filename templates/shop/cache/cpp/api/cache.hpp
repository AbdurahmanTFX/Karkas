#pragma once
// Keeps what was computed for a while: at most `limit` entries, each for `ttl` seconds. No locks: one thread, or a mutex around it.
#include <cstddef>
#include <functional>
#include <list>
#include <optional>
#include <unordered_map>
#include <utility>

namespace cache {

using Clock = std::function<double()>;  // seconds

double steady_seconds();

// Key: any type std::unordered_map takes. Value: any type that can be copied; make a large one a std::shared_ptr<const T>.
template <class Key, class Value>
class Cache {
 public:
  // ttl 0: an entry lives until it is pushed out.
  explicit Cache(std::size_t limit, double ttl = 0, Clock clock = steady_seconds) : limit_(limit), ttl_(ttl), clock_(std::move(clock)) {}

  std::optional<Value> get(const Key& key) {
    const auto it = at_.find(key);
    if (it == at_.end()) return std::nullopt;
    if (over(*it->second)) {
      remove(key);
      return std::nullopt;
    }
    entries_.splice(entries_.begin(), entries_, it->second);
    return it->second->value;
  }

  void put(const Key& key, Value value) {
    remove(key);
    if (limit_ == 0) return;
    if (entries_.size() >= limit_) drop_expired();
    if (entries_.size() >= limit_) remove(Key(entries_.back().key));
    entries_.push_front({key, std::move(value), clock_() + ttl_});
    at_[key] = entries_.begin();
  }

  // False: it was not there.
  bool remove(const Key& key) {
    const auto it = at_.find(key);
    if (it == at_.end()) return false;
    entries_.erase(it->second);
    at_.erase(it);
    return true;
  }

  // Of those whose time is not over.
  std::size_t size() {
    drop_expired();
    return entries_.size();
  }

 private:
  struct Entry {
    Key key;
    Value value;
    double until;
  };

  bool over(const Entry& e) const { return ttl_ > 0 && clock_() >= e.until; }

  void drop_expired() {
    for (auto it = entries_.begin(); it != entries_.end();) {
      if (over(*it)) {
        at_.erase(it->key);
        it = entries_.erase(it);
      } else {
        ++it;
      }
    }
  }

  std::size_t limit_;
  double ttl_;
  Clock clock_;
  std::list<Entry> entries_;  // what was used last stands first
  std::unordered_map<Key, typename std::list<Entry>::iterator> at_;
};

}  // namespace cache
