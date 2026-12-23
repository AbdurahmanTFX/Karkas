#include <doctest/doctest.h>

#include <vector>

#include "retry.hpp"

namespace {

// Fails `failures` times, then works; writes down the waits.
struct Bench {
  int failures = 0, calls = 0;
  std::vector<double> waits;
  retry::Options options;

  Bench() {
    options.sleep = [this](double s) { waits.push_back(s); };
    options.chance = [] { return 1.0; };
  }
  retry::Outcome run(bool final = false) {
    return retry::retry([&]() -> retry::Attempt { return ++calls > failures ? retry::Attempt{true, "", false} : retry::Attempt{false, "error " + std::to_string(calls), final}; }, options);
  }
};

}  // namespace

TEST_CASE("retry.G1 a call that fails is made again until it works") {
  Bench b;
  b.failures = 2;
  const auto r = b.run();
  CHECK(r.ok);
  CHECK(r.attempts == 3);
  CHECK(r.error.empty());
  CHECK(b.calls == 3);
  CHECK(b.waits.size() == 2);
}

TEST_CASE("retry.G1 never more often than the attempts allow") {
  for (int attempts : {0, 1, 4}) {
    Bench b;
    b.failures = 100;
    b.options.attempts = attempts;
    const auto r = b.run();
    CHECK_FALSE(r.ok);
    CHECK(b.calls == (attempts < 1 ? 1 : attempts));  // it is made once in any case
    CHECK(r.attempts == b.calls);
    CHECK(b.waits.size() + 1 == static_cast<std::size_t>(b.calls));
  }
  Bench b;
  b.failures = 100;
  b.run();
  CHECK(b.calls == 5);  // when nobody says how often
}

TEST_CASE("retry.G2 the waits double up to the longest one") {
  Bench b;
  b.failures = 100;
  b.options.attempts = 6;
  b.options.first = 1;
  b.options.longest = 5;
  b.run();
  CHECK(b.waits == std::vector<double>{1, 2, 4, 5, 5});
  Bench usual;  // when nobody says how long
  usual.failures = 100;
  usual.options.attempts = 9;
  usual.run();
  REQUIRE(usual.waits.size() == 8);
  CHECK(usual.waits.front() == 0.1);
  CHECK(usual.waits.back() == 10);
}

TEST_CASE("retry.G2 a random part keeps callers apart") {
  Bench b;
  b.failures = 100;
  b.options.attempts = 3;
  b.options.first = 1;
  b.options.chance = [] { return 0.0; };
  b.run();
  CHECK(b.waits == std::vector<double>{0.5, 1});  // half of the wait at least
  for (int i = 0; i < 100; ++i) {
    const double share = retry::random_share();
    CHECK(share >= 0);
    CHECK(share < 1);
  }
  CHECK(retry::random_share() != retry::random_share());
}

TEST_CASE("retry.G3 the last error comes back when every attempt failed") {
  Bench b;
  b.failures = 100;
  b.options.attempts = 3;
  CHECK(b.run().error == "error 3");
}

TEST_CASE("retry.G4 a final error is not tried again") {
  Bench b;
  b.failures = 100;
  const auto r = b.run(true);
  CHECK_FALSE(r.ok);
  CHECK(r.error == "error 1");
  CHECK(b.calls == 1);
  CHECK(b.waits.empty());
}
