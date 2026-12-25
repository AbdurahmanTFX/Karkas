#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "job_queue.hpp"

namespace {

struct Bench {
  double now = 0;
  job_queue::JobQueue<std::string> queue{2, 10, [this] { return now; }};

  std::string next() {
    const auto t = queue.take();
    return t ? t->job : "nothing";
  }
};
using Jobs = std::vector<std::string>;

}  // namespace

TEST_CASE("job_queue.G1 the urgent first, among equals the older one") {
  Bench b;
  b.queue.add("a");
  b.queue.add("b");
  b.queue.add("fire", 5);
  b.queue.add("some day", -1);
  CHECK(Jobs{b.next(), b.next(), b.next(), b.next(), b.next()} == Jobs{"fire", "a", "b", "some day", "nothing"});
  struct Resize {
    int width;
  };
  job_queue::JobQueue<Resize> pictures(1, 10);  // any type
  pictures.add({640});
  pictures.add({320}, 1);
  const auto t = pictures.take();
  REQUIRE(t);
  CHECK(t->job.width == 320);
}

TEST_CASE("job_queue.G2 a taken job is given to nobody else") {
  Bench b;
  const int id = b.queue.add("a");
  const auto t = b.queue.take();
  REQUIRE(t);
  CHECK(t->id == id);
  CHECK(t->attempt == 1);
  b.now = 9.9;
  CHECK(b.next() == "nothing");
  CHECK(b.queue.size() == 1);
}

TEST_CASE("job_queue.G2 a job that is done is gone") {
  Bench b;
  b.queue.add("a");
  b.queue.add("b");
  const auto t = b.queue.take();
  const auto other = b.queue.take();
  REQUIRE(t);
  REQUIRE(other);
  CHECK(b.queue.done(*t));
  CHECK_FALSE(b.queue.done(*t));
  CHECK_FALSE(b.queue.failed(*t));
  CHECK(b.queue.size() == 1);
  CHECK(b.queue.done(*other));  // another job, not touched by that
  b.now = 100;
  CHECK(b.next() == "nothing");
  CHECK(b.queue.size() == 0);
  CHECK(b.queue.dead().empty());
}

TEST_CASE("job_queue.G3 a job whose worker is silent is given again") {
  Bench b;
  b.queue.add("a");
  b.queue.take();
  b.now = 10;
  const auto t = b.queue.take();
  REQUIRE(t);
  CHECK(t->job == "a");
  CHECK(t->attempt == 2);
  const double before = job_queue::steady_seconds();
  CHECK(job_queue::steady_seconds() >= before);
}

TEST_CASE("job_queue.G3 the answer of a worker that came too late counts for nothing") {
  Bench b;
  b.queue.add("a");
  const auto slow = b.queue.take();
  b.now = 10;
  const auto quick = b.queue.take();
  REQUIRE(slow);
  REQUIRE(quick);
  CHECK_FALSE(b.queue.done(*slow));
  CHECK_FALSE(b.queue.failed(*slow));
  CHECK(b.queue.size() == 1);
  CHECK(b.queue.done(*quick));
}

TEST_CASE("job_queue.G4 a failed job comes again behind its equals") {
  Bench b;
  b.queue.add("a");
  b.queue.add("b");
  b.queue.add("later", -1);
  const auto t = b.queue.take();
  REQUIRE(t);
  CHECK(b.queue.failed(*t));
  CHECK_FALSE(b.queue.done(*t));  // it waits again, nobody has it
  CHECK(Jobs{b.next(), b.next(), b.next()} == Jobs{"b", "a", "later"});
}

TEST_CASE("job_queue.G5 a job that always fails is kept aside") {
  Bench b;
  b.queue.add("bad");
  for (int i = 0; i < 2; ++i) {
    CHECK(b.queue.dead().empty());
    const auto t = b.queue.take();
    REQUIRE(t);
    b.queue.failed(*t);
  }
  CHECK(b.next() == "nothing");
  CHECK(b.queue.dead() == Jobs{"bad"});
  CHECK(b.queue.size() == 0);
}

TEST_CASE("job_queue.G5 a job whose workers always vanish is kept aside too") {
  Bench b;
  b.queue.add("crashes the worker");
  b.queue.take();
  b.now = 10;
  b.queue.take();
  b.now = 20;
  CHECK(b.next() == "nothing");
  CHECK(b.queue.dead() == Jobs{"crashes the worker"});
}
