#include <doctest/doctest.h>

#include <optional>
#include <string>

#include "idempotency.hpp"

using idempotency::How;

namespace {

struct Bench {
  double now = 0;
  int runs = 0;
  bool works = true;
  idempotency::Idempotency<std::string> once{10, [this] { return now; }};

  idempotency::Result<std::string> pay(const std::string& key, const std::string& request = "pay 5") {
    return once.run(key, request, [&]() -> std::optional<std::string> {
      ++runs;
      return works ? std::optional("receipt " + std::to_string(runs)) : std::nullopt;
    });
  }
};

}  // namespace

TEST_CASE("idempotency.G1 a request that comes again gets the first answer") {
  Bench b;
  const auto first = b.pay("k1");
  CHECK(first.how == How::ran);
  CHECK(first.answer == "receipt 1");
  const auto second = b.pay("k1");
  CHECK(second.how == How::again);
  CHECK(second.answer == "receipt 1");
  CHECK(b.runs == 1);
}

TEST_CASE("idempotency.G1 each key has an answer of its own") {
  Bench b;
  CHECK(b.pay("k1").answer == "receipt 1");
  CHECK(b.pay("k2").answer == "receipt 2");
  CHECK(b.pay("k1").answer == "receipt 1");
  CHECK(b.once.size() == 2);
  struct Receipt {  // any type, one without an empty value too
    explicit Receipt(int n) : number(n) {}
    int number;
  };
  idempotency::Idempotency<Receipt> once(10);
  const auto paid = once.run("k", "pay 5", [] { return std::optional(Receipt(7)); });
  REQUIRE(paid.answer);
  CHECK(paid.answer->number == 7);
}

TEST_CASE("idempotency.G2 a request that failed may come again") {
  Bench b;
  b.works = false;
  const auto lost = b.pay("k1");
  CHECK(lost.how == How::failed);
  CHECK_FALSE(lost.answer);
  b.works = true;
  CHECK(b.pay("k1").how == How::ran);
  CHECK(b.runs == 2);
}

TEST_CASE("idempotency.G3 the same key with another request is refused") {
  Bench b;
  b.pay("k1");
  const auto other = b.pay("k1", "pay 500");
  CHECK(other.how == How::conflict);
  CHECK_FALSE(other.answer);
  CHECK(b.runs == 1);
  CHECK(b.pay("k1").answer == "receipt 1");
}

TEST_CASE("idempotency.G4 an answer is forgotten when its time is over") {
  Bench b;
  b.now = 5;
  b.pay("k1");
  b.now = 14.9;
  CHECK(b.pay("k1").how == How::again);
  b.now = 15;
  CHECK(b.pay("k1").how == How::ran);
  const double before = idempotency::steady_seconds();
  CHECK(idempotency::steady_seconds() >= before);
}

TEST_CASE("idempotency.G4 what nobody asks for again does not stay") {
  Bench b;
  for (int i = 0; i < 20; ++i) b.pay("k" + std::to_string(i));
  CHECK(b.once.size() == 20);
  b.now = 10;
  CHECK(b.once.size() == 0);
}
