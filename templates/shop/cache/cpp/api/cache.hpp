#pragma once
// Keeps what was computed for a while: at most `limit` entries, each for `ttl` seconds. No locks: one thread, or a mutex around it.
#include <cstddef>
#include <functional>
#include <list>
#include <optional>
#include <string>
#include <unordered_map>

namespace cache {

using Key = std::string;
using Value = std::string;              // put the type of your project here
using Clock = std::function<double()>;  // seconds

double steady_seconds();

class Cache {
 public:
  // ttl 0: an entry lives until it is pushed out.
  explicit Cache(std::size_t limit, double ttl = 0, Clock clock = steady_seconds);

  std::optional<Value> get(const Key& key);
  void put(const Key& key, Value value);
  bool remove(const Key& key);  // false: it was not there
  std::size_t size();           // of those whose time is not over

 private:
  struct Entry {
    Key key;
    Value value;
    double until;
  };
  bool over(const Entry& e) const;
  void drop_expired();

  std::size_t limit_;
  double ttl_;
  Clock clock_;
  std::list<Entry> entries_;  // what was used last stands first
  std::unordered_map<Key, std::list<Entry>::iterator> at_;
};

}  // namespace cache
