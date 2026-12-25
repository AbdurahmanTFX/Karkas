#include <doctest/doctest.h>

#include "circuit_breaker.hpp"

namespace {

struct Bench {
  double now = 100;
  circuit_breaker::CircuitBreaker breaker{3, 10, [this] { return now; }};

  void fail(int times) {
    for (int i = 0; i < times; ++i) breaker.failure();
  }
};

}  // namespace

TEST_CASE("circuit_breaker.G1 after enough failures in a row calls are refused") {
  Bench b;
  b.fail(2);
  CHECK(b.breaker.allow());
  b.fail(1);
  CHECK_FALSE(b.breaker.allow());
  b.now += 9.9;
  CHECK_FALSE(b.breaker.allow());
}

TEST_CASE("circuit_breaker.G1 a success in between begins the count anew") {
  Bench b;
  b.fail(2);
  b.breaker.success();
  b.fail(2);
  CHECK(b.breaker.allow());
  b.fail(1);
  CHECK_FALSE(b.breaker.allow());
}

TEST_CASE("circuit_breaker.G2 after the pause one call tries") {
  Bench b;
  b.fail(3);
  b.now += 10;
  CHECK(b.breaker.allow());
  CHECK_FALSE(b.breaker.allow());
  CHECK_FALSE(b.breaker.allow());
  const double before = circuit_breaker::steady_seconds();
  CHECK(circuit_breaker::steady_seconds() >= before);
}

TEST_CASE("circuit_breaker.G2 a trial that never answered is followed by another one") {
  Bench b;
  b.fail(3);
  b.now += 10;
  CHECK(b.breaker.allow());
  b.now += 9.9;
  CHECK_FALSE(b.breaker.allow());
  b.now += 0.2;
  CHECK(b.breaker.allow());
}

TEST_CASE("circuit_breaker.G3 a trial that works lets every call through") {
  Bench b;
  b.fail(3);
  b.now += 10;
  CHECK(b.breaker.allow());
  b.breaker.success();
  CHECK(b.breaker.allow());
  CHECK(b.breaker.allow());
  b.fail(2);  // the count is new too
  CHECK(b.breaker.allow());
}

TEST_CASE("circuit_breaker.G3 a trial that fails begins the pause anew") {
  Bench b;
  b.fail(3);
  b.now += 10;
  CHECK(b.breaker.allow());
  b.now += 4;
  b.breaker.failure();
  b.now += 9.9;
  CHECK_FALSE(b.breaker.allow());
  b.now += 0.2;
  CHECK(b.breaker.allow());
}
