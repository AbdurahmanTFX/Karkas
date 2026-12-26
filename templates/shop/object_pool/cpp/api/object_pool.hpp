#pragma once
// Keeps things that are dear to make for their next use. No locks.
#include <cstddef>
#include <functional>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>

namespace object_pool {

// Object: any type, also one that can be neither copied nor moved.
template <class Object>
class ObjectPool {
 public:
  using Make = std::function<std::unique_ptr<Object>()>;
  using Clean = std::function<void(Object&)>;

  // At most `most` objects at a time. `clean` makes a used one as new.
  ObjectPool(std::size_t most, Make make, Clean clean) : most_(most), make_(std::move(make)), clean_(std::move(clean)) {}

  // nullptr: all are in use, or none could be made. It stays the pool's.
  Object* take() {
    if (free_.empty()) {
      if (all_.size() >= most_) return nullptr;
      auto fresh = make_();
      if (!fresh) return nullptr;
      free_.push_back(fresh.get());
      all_.push_back(std::move(fresh));
    }
    auto* object = free_.back();
    free_.pop_back();
    used_.insert(object);
    return object;
  }

  // False: it is not one that was taken.
  bool give(Object* object) {
    if (used_.erase(object) == 0) return false;
    clean_(*object);
    free_.push_back(object);
    return true;
  }

  // Objects made so far, in use or not.
  std::size_t size() const { return all_.size(); }

 private:
  std::size_t most_;
  Make make_;
  Clean clean_;
  std::vector<std::unique_ptr<Object>> all_;
  std::vector<Object*> free_;
  std::unordered_set<Object*> used_;
};

}  // namespace object_pool
