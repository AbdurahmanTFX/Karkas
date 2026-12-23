#pragma once
// Keeps things that are dear to make for their next use. No locks.
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace object_pool {

using Object = std::string;  // put the type of your project here

class ObjectPool {
 public:
  using Make = std::function<std::unique_ptr<Object>()>;
  using Clean = std::function<void(Object&)>;

  // At most `most` objects at a time. `clean` makes a used one as new.
  ObjectPool(std::size_t most, Make make, Clean clean);

  Object* take();             // nullptr: all are in use, or none could be made; it stays the pool's
  bool give(Object* object);  // false: it is not one that was taken
  std::size_t size() const;   // objects made so far, in use or not

 private:
  std::size_t most_;
  Make make_;
  Clean clean_;
  std::vector<std::unique_ptr<Object>> all_;
  std::vector<Object*> free_;
  std::unordered_set<Object*> used_;
};

}  // namespace object_pool
