#include <doctest/doctest.h>

#include <stdexcept>
#include <string>
#include <vector>

#include "outbox.hpp"

namespace {

using Message = outbox::Message<std::string>;
using Outbox = outbox::Outbox<std::string>;
using Texts = std::vector<std::string>;
struct Bench {
  std::vector<Message> disk;
  bool full = false;
  Texts got;
  int refuse = 0;  // so many deliveries fail

  Outbox open() {
    return Outbox([this](const std::vector<Message>& all) { return full ? false : (disk = all, true); }, disk);
  }
  Outbox::Deliver receiver() {
    return [this](const Message& m) {
      if (refuse > 0) return --refuse, false;
      got.push_back(m.body);
      return true;
    };
  }
};

}  // namespace

TEST_CASE("outbox.G1 messages arrive in the order they were added") {
  Bench b;
  auto box = b.open();
  for (const char* text : {"a", "b", "c"}) CHECK(box.add(text));
  CHECK(box.waiting() == 3);
  CHECK(box.send(b.receiver()) == 3);
  CHECK(b.got == Texts{"a", "b", "c"});
  struct Order {
    int number;
  };
  std::size_t stored = 0;
  outbox::Outbox<Order> orders([&stored](const std::vector<outbox::Message<Order>>& all) { return stored = all.size(), true; });  // any type
  orders.add({17});
  CHECK(stored == 1);
  CHECK(orders.send([](const outbox::Message<Order>& m) { return m.body.number == 17; }) == 1);
}

TEST_CASE("outbox.G1 a message that was taken is not sent again") {
  Bench b;
  auto box = b.open();
  box.add("a");
  box.send(b.receiver());
  CHECK(box.waiting() == 0);
  CHECK(box.send(b.receiver()) == 0);
  CHECK(b.disk.empty());
  CHECK(b.got == Texts{"a"});
}

TEST_CASE("outbox.G2 a message that is not taken stays first and is tried again") {
  Bench b;
  auto box = b.open();
  box.add("a");
  box.add("b");
  b.refuse = 1;
  CHECK(box.send(b.receiver()) == 0);
  CHECK(b.got.empty());
  CHECK(box.waiting() == 2);
  CHECK(box.send(b.receiver()) == 2);
  CHECK(b.got == Texts{"a", "b"});
}

TEST_CASE("outbox.G2 an error of the receiver loses nothing") {
  Bench b;
  auto box = b.open();
  box.add("a");
  CHECK_THROWS(box.send([&](const Message&) -> bool {
    box.add("b");
    throw std::runtime_error("no network");
  }));
  CHECK(box.send(b.receiver()) == 2);
  CHECK(b.got == Texts{"a", "b"});
}

TEST_CASE("outbox.G3 what was not delivered is there after a restart") {
  Bench b;
  {
    auto box = b.open();
    box.add("a");
    box.add("b");
    int count = 0;
    box.send([&](const Message&) { return ++count == 1; });
  }
  auto box = b.open();
  CHECK(box.waiting() == 1);
  const auto id = box.add("c");
  REQUIRE(id);
  CHECK(*id == 3);  // no number twice
  CHECK(b.disk == std::vector<Message>{{2, "b"}, {3, "c"}});
  box.send(b.receiver());
  CHECK(b.got == Texts{"b", "c"});
}

TEST_CASE("outbox.G3 a message that could not be stored is not added") {
  Bench b;
  auto box = b.open();
  b.full = true;
  CHECK_FALSE(box.add("a"));
  CHECK(box.waiting() == 0);
  b.full = false;
  CHECK(box.add("b") == 1);
  box.send(b.receiver());
  CHECK(b.got == Texts{"b"});
}
