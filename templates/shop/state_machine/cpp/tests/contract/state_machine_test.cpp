#include <doctest/doctest.h>

#include <vector>

#include "state_machine.hpp"

namespace {

using state_machine::StateMachine;
const state_machine::Table kOrder = {
    {{"new", "pay"}, "paid"}, {{"paid", "send"}, "sent"}, {{"new", "cancel"}, "cancelled"}, {{"paid", "cancel"}, "refunded"}, {{"paid", "note"}, "paid"}};

}  // namespace

TEST_CASE("state_machine.G1 an event leads to the state of the table") {
  StateMachine order("new", kOrder);
  CHECK(order.state() == "new");
  CHECK(order.fire("pay"));
  CHECK(order.state() == "paid");
  CHECK(order.fire("cancel"));  // the same event elsewhere leads elsewhere
  CHECK(order.state() == "refunded");
}

TEST_CASE("state_machine.G2 an event that does not fit changes nothing") {
  int told = 0;
  StateMachine order("new", kOrder, [&](const auto&, const auto&, const auto&) { ++told; });
  CHECK_FALSE(order.fire("send"));
  CHECK_FALSE(order.fire("fly"));
  CHECK(order.state() == "new");
  CHECK(told == 0);
}

TEST_CASE("state_machine.G2 what fits can be asked before") {
  StateMachine order("new", kOrder);
  CHECK(order.can("pay"));
  CHECK_FALSE(order.can("send"));
  CHECK(order.state() == "new");
  order.fire("pay");
  CHECK_FALSE(order.can("pay"));
  CHECK(order.can("send"));
}

TEST_CASE("state_machine.G3 a change is told once and after it happened") {
  std::vector<std::string> told;
  StateMachine* self = nullptr;
  StateMachine order("new", kOrder, [&](const auto& from, const auto& event, const auto& to) {
    told.push_back(from + " " + event + " " + to + " " + self->state());
  });
  self = &order;
  order.fire("pay");
  order.fire("note");
  CHECK(told == std::vector<std::string>{"new pay paid paid", "paid note paid paid"});
}

TEST_CASE("state_machine.G3 the listener may fire the next event") {
  StateMachine* self = nullptr;
  StateMachine order("new", kOrder, [&](const auto&, const auto&, const auto& to) {
    if (to == "paid") self->fire("send");
  });
  self = &order;
  CHECK(order.fire("pay"));
  CHECK(order.state() == "sent");
}
