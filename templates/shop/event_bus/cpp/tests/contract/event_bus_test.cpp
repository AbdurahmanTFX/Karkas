#include <doctest/doctest.h>

#include <stdexcept>
#include <string>
#include <vector>

#include "event_bus.hpp"

using EventBus = event_bus::EventBus<std::string>;
using Heard = std::vector<std::string>;

TEST_CASE("event_bus.G1 a listener gets the events of its topic") {
  EventBus bus;
  Heard heard;
  bus.on("saved", [&](const std::string& e) { heard.push_back(e); });
  bus.on("closed", [&](const std::string& e) { heard.push_back("closed " + e); });
  CHECK(bus.emit("saved", "a").empty());
  bus.emit("saved", "b");
  bus.emit("nobody listens", "c");
  CHECK(heard == Heard{"a", "b"});
  struct Moved {
    int x, y;
  };
  event_bus::EventBus<Moved> mouse;  // any type
  int sum = 0;
  mouse.on("moved", [&sum](const Moved& m) { sum += m.x * m.y; });
  mouse.emit("moved", {3, 5});
  CHECK(sum == 15);
}

TEST_CASE("event_bus.G1 listeners are told in the order they joined") {
  EventBus bus;
  Heard heard;
  for (const char* name : {"one", "two", "three"}) bus.on("t", [&heard, name](const std::string&) { heard.push_back(name); });
  bus.emit("t", "");
  CHECK(heard == Heard{"one", "two", "three"});
}

TEST_CASE("event_bus.G1 one that left gets nothing more") {
  EventBus bus;
  Heard heard;
  const int first = bus.on("t", [&](const std::string&) { heard.push_back("first"); });
  const int second = bus.on("t", [&](const std::string&) { heard.push_back("second"); });
  CHECK(first != second);
  CHECK(bus.off(first));
  CHECK_FALSE(bus.off(first));
  bus.emit("t", "");
  CHECK(heard == Heard{"second"});
}

TEST_CASE("event_bus.G2 one that leaves during an event is not told any more") {
  EventBus bus;
  Heard heard;
  int own = 0, later = 0;
  own = bus.on("t", [&](const std::string&) {
    heard.push_back("once");
    bus.off(own);
    bus.off(later);
  });
  later = bus.on("t", [&](const std::string&) { heard.push_back("later"); });
  bus.on("t", [&](const std::string&) { heard.push_back("last"); });
  bus.emit("t", "");
  bus.emit("t", "");
  CHECK(heard == Heard{"once", "last", "last"});
}

TEST_CASE("event_bus.G2 one that joins during an event hears the next one") {
  EventBus bus;
  Heard heard;
  bool joined = false;
  bus.on("t", [&](const std::string&) {
    if (joined) return;
    joined = true;
    bus.on("t", [&](const std::string& e) { heard.push_back(e); });
  });
  bus.emit("t", "a");
  CHECK(heard.empty());
  bus.emit("t", "b");
  CHECK(heard == Heard{"b"});
}

TEST_CASE("event_bus.G3 a listener that fails stops nobody") {
  EventBus bus;
  Heard heard;
  bus.on("t", [](const std::string&) { throw std::runtime_error("disk full"); });
  bus.on("t", [](const std::string&) { throw 7; });
  bus.on("t", [&](const std::string& e) { heard.push_back(e); });
  CHECK(bus.emit("t", "a") == Heard{"disk full", "unknown error"});
  CHECK(heard == Heard{"a"});
}
