#include <doctest/doctest.h>

#include <stdexcept>
#include <string>
#include <vector>

#include "scheduler.hpp"

namespace {

using Calls = std::vector<std::string>;
struct Bench {
  double now = 0;
  Calls calls;
  scheduler::Scheduler s{[this] { return now; }};

  scheduler::Call say(std::string name) {
    return [this, name] { calls.push_back(name); };
  }
  std::optional<double> run(double time) {
    now = time;
    return s.run();
  }
};

}  // namespace

TEST_CASE("scheduler.G1 what is due is called and the earliest first") {
  Bench b;
  b.s.at(5, b.say("five"));
  b.s.at(2, b.say("two"));
  b.s.at(9, b.say("nine"));
  b.run(1.9);
  CHECK(b.calls.empty());
  b.run(5);
  b.run(6);
  CHECK(b.calls == Calls{"two", "five"});
  const double before = scheduler::steady_seconds();
  CHECK(scheduler::steady_seconds() >= before);
}

TEST_CASE("scheduler.G1 a repeated call comes at every period") {
  Bench b;
  b.now = 1;
  b.s.every(1, b.say("tick"));
  for (const double time : {1.9, 2.0, 2.9, 3.0, 4.0}) {
    b.run(time);
    b.calls.push_back("|");
  }
  CHECK(b.calls == Calls{"|", "tick", "|", "|", "tick", "|", "tick", "|"});
}

TEST_CASE("scheduler.G1 a call that is added by a call waits for the next look") {
  Bench b;
  b.s.at(1, [&] { b.s.at(0, b.say("added")); });
  CHECK(b.run(1) == 0.0);
  CHECK(b.calls.empty());
  CHECK_FALSE(b.run(1));
  CHECK(b.calls == Calls{"added"});
}

TEST_CASE("scheduler.G1 a call that fails loses none of the others") {
  Bench b;
  b.s.at(1, [] { throw std::runtime_error("broken"); });
  b.s.at(2, b.say("behind"));
  CHECK_THROWS(b.run(3));
  b.run(3);
  CHECK(b.calls == Calls{"behind"});
}

TEST_CASE("scheduler.G2 after a long sleep a repeated call happens once and keeps its beat") {
  Bench b;
  b.now = 3;
  b.s.every(10, b.say("tick"));
  CHECK(b.run(47) == doctest::Approx(6));
  CHECK(b.calls == Calls{"tick"});
  CHECK(b.run(53) == doctest::Approx(10));
  CHECK(b.calls == Calls{"tick", "tick"});
}

TEST_CASE("scheduler.G3 what was cancelled is not called") {
  Bench b;
  const int once = b.s.at(1, b.say("once"));
  const int often = b.s.every(1, b.say("often"));
  CHECK(once != often);
  b.s.at(3, b.say("stays"));
  CHECK(b.s.cancel(once));
  CHECK(b.s.cancel(often));
  CHECK_FALSE(b.s.cancel(often));
  b.run(3);
  CHECK(b.calls == Calls{"stays"});
}

TEST_CASE("scheduler.G3 a call cancels another one that is due as well") {
  Bench b;
  int own = 0, later = 0;
  own = b.s.every(1, [&] {
    b.calls.push_back("first");
    b.s.cancel(own);
    b.s.cancel(later);
  });
  later = b.s.at(2, b.say("later"));
  b.run(2);
  b.run(9);
  CHECK(b.calls == Calls{"first"});
}

TEST_CASE("scheduler.G4 the wait until the next call") {
  Bench b;
  CHECK_FALSE(b.run(0));
  b.s.at(8, b.say("a"));
  b.s.at(5, b.say("b"));
  CHECK(b.run(1) == doctest::Approx(4));
  CHECK(b.run(6) == doctest::Approx(2));
  CHECK_FALSE(b.run(8));
}
