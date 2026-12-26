#include <doctest/doctest.h>

#include <memory>
#include <string>

#include "object_pool.hpp"

namespace {

struct Bench {
  int made = 0;
  bool broken = false;
  object_pool::ObjectPool<std::string> pool{2,
                               [this] {
                                 ++made;
                                 return broken ? nullptr : std::make_unique<std::string>("new");
                               },
                               [](std::string& object) { object = "new"; }};
};

}  // namespace

TEST_CASE("object_pool.G1 what was given back is taken again") {
  Bench b;
  auto* first = b.pool.take();
  REQUIRE(first != nullptr);
  CHECK(b.pool.give(first));
  CHECK(b.pool.take() == first);
  CHECK(b.made == 1);
  struct Bullet {
    double x;
  };
  object_pool::ObjectPool<Bullet> bullets(1, [] { return std::make_unique<Bullet>(Bullet{1}); }, [](Bullet& bullet) { bullet.x = 0; });  // any type
  auto* bullet = bullets.take();
  REQUIRE(bullet != nullptr);
  bullets.give(bullet);
  CHECK(bullets.take()->x == 0);
}

TEST_CASE("object_pool.G1 an object comes as new") {
  Bench b;
  auto* object = b.pool.take();
  REQUIRE(object != nullptr);
  *object = "used";
  b.pool.give(object);
  CHECK(*b.pool.take() == "new");
}

TEST_CASE("object_pool.G2 never more objects than the limit") {
  Bench b;
  auto* first = b.pool.take();
  auto* second = b.pool.take();
  CHECK(first != second);
  CHECK(b.pool.take() == nullptr);
  CHECK(b.pool.size() == 2);
  b.pool.give(second);
  CHECK(b.pool.take() == second);
  Bench none;
  none.broken = true;
  CHECK(none.pool.take() == nullptr);
  none.broken = false;
  CHECK(none.pool.take() != nullptr);  // one that could not be made does not count
  CHECK(none.pool.take() != nullptr);
}

TEST_CASE("object_pool.G3 an object given back twice is refused") {
  Bench b;
  auto* object = b.pool.take();
  CHECK(b.pool.give(object));
  CHECK_FALSE(b.pool.give(object));
  CHECK(b.pool.take() != b.pool.take());
}

TEST_CASE("object_pool.G3 an object of somebody else is refused") {
  Bench b;
  std::string mine = "mine";
  CHECK_FALSE(b.pool.give(&mine));
  CHECK_FALSE(b.pool.give(nullptr));
  CHECK(mine == "mine");
  CHECK(*b.pool.take() == "new");
}
