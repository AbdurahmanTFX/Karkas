#include "object_pool.hpp"

#include <utility>

namespace object_pool {

ObjectPool::ObjectPool(std::size_t most, Make make, Clean clean) : most_(most), make_(std::move(make)), clean_(std::move(clean)) {}

Object* ObjectPool::take() {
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

bool ObjectPool::give(Object* object) {
  if (used_.erase(object) == 0) return false;
  clean_(*object);
  free_.push_back(object);
  return true;
}

std::size_t ObjectPool::size() const { return all_.size(); }

}  // namespace object_pool
