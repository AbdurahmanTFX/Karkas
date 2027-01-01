#include <doctest/doctest.h>

#include <limits>
#include <stdexcept>
#include <utility>

#include "rate_limiter.hpp"

namespace {

struct Bench {
  double now = 50;
  rate_limiter::RateLimiter limiter;

  Bench(double rate, double burst) : limiter(rate, burst, [this] { return now; }) {}
  int passed(int requests, const std::string& key = "a") {
    int n = 0;
    for (int i = 0; i < requests; ++i) n += limiter.take(key) == 0 ? 1 : 0;
    return n;
  }
};

}  // namespace

TEST_CASE("rate_limiter.G1 a burst passes and the next one is refused") {
  Bench b(2, 3);
  CHECK(b.passed(3) == 3);
  CHECK(b.limiter.take("a") > 0);
}

TEST_CASE("rate_limiter.G1 over a long time no more than the rate") {
  Bench b(2, 3);
  int passed = 0;
  for (int i = 0; i < 1000; ++i, b.now += 0.1) passed += b.passed(1);  // ten a second for 100 seconds
  CHECK(passed >= 200);
  CHECK(passed <= 203);
}

TEST_CASE("rate_limiter.G1 each key has its own share") {
  Bench b(1, 2);
  CHECK(b.passed(5, "a") == 2);
  CHECK(b.passed(5, "b") == 2);
}

TEST_CASE("rate_limiter.G1 a rest gives back no more than the burst") {
  Bench b(1, 2);
  CHECK(b.passed(5) == 2);
  b.now += 1;
  CHECK(b.passed(5) == 1);
  b.now += 1000;
  CHECK(b.passed(5) == 2);
  const double before = rate_limiter::steady_seconds();
  CHECK(rate_limiter::steady_seconds() >= before);
}

TEST_CASE("rate_limiter.G2 after the wait the next one passes") {
  Bench b(3, 1);
  CHECK(b.passed(1) == 1);
  b.now += 0.1;
  const double wait = b.limiter.take("a");
  CHECK(wait == doctest::Approx(1.0 / 3 - 0.1));
  b.now += wait * 0.9;
  CHECK(b.passed(1) == 0);
  b.now += wait * 0.1;
  CHECK(b.passed(1) == 1);
}

TEST_CASE("rate_limiter.G2 a refused request costs nothing") {
  Bench b(1, 1);
  CHECK(b.passed(1) == 1);
  CHECK(b.passed(100) == 0);
  CHECK(b.limiter.take("a") == doctest::Approx(1));
  b.now += 1;
  CHECK(b.passed(1) == 1);
}

TEST_CASE("rate_limiter.G2 settings that let nobody pass are refused") {
  const double none = std::numeric_limits<double>::quiet_NaN();
  for (const auto& [rate, burst] : {std::pair{0.0, 3.0}, {-1.0, 3.0}, {none, 3.0}, {2.0, 0.5}, {2.0, 0.0}, {2.0, none}}) {
    CAPTURE(rate);
    CAPTURE(burst);
    CHECK_THROWS_AS((rate_limiter::RateLimiter{rate, burst}), std::invalid_argument);
  }
  Bench b(0.01, 1);
  CHECK(b.passed(2) == 1);
  Bench hair(1.0 / 49, 1.0 / 49 * 49);  // a hair below 1 is 1
  CHECK(hair.passed(2) == 1);
}

TEST_CASE("rate_limiter.G1 a rate without an end lets everybody pass") {
  Bench b(std::numeric_limits<double>::infinity(), 5);
  CHECK(b.passed(20) == 20);
}

TEST_CASE("rate_limiter.G3 a key that has rested is forgotten") {
  Bench b(2, 4);
  for (int i = 0; i < 50; ++i) b.passed(1, "stranger " + std::to_string(i));
  b.now += 0.25;
  b.passed(4, "busy");
  CHECK(b.limiter.size() == 51);
  b.now += 1.75;  // the strangers have rested, the busy one has not
  b.passed(1, "a");
  CHECK(b.limiter.size() == 2);
  CHECK(b.passed(5, "busy") == 3);
  b.now += 2;  // both have
  b.passed(1, "b");
  CHECK(b.limiter.size() == 1);
}
