// A game with two bullets at a time.
#include <cstdio>
#include <memory>

#include "object_pool.hpp"

struct Bullet {
  double x = 0;
};

int main() {
  object_pool::ObjectPool<Bullet> pool(2, [] { return std::make_unique<Bullet>(); }, [](Bullet& bullet) { bullet.x = 0; });
  auto* first = pool.take();
  pool.take();
  first->x = 90;
  const auto say = [](bool yes) { return yes ? "yes" : "no"; };
  std::printf("a third one: %s\n", say(pool.take() != nullptr));
  std::printf("the first hit the wall and is given back: %s\n", say(pool.give(first)));
  std::printf("twice: %s\n", say(pool.give(first)));
  const auto* again = pool.take();
  std::printf("the next shot is the same object: %s, x = %.0f\n", say(again == first), again->x);
  std::printf("made so far: %zu\n", pool.size());
}
