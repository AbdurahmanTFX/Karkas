#pragma once
// Moves from state to state by a table of what is allowed. No locks.
//
//   StateMachine order("new", {{{"new", "pay"}, "paid"}, {{"paid", "send"}, "sent"}, {{"new", "cancel"}, "cancelled"}});
#include <functional>
#include <map>
#include <string>
#include <utility>

namespace state_machine {

using State = std::string;  // or an enum of your project
using Event = std::string;
using Table = std::map<std::pair<State, Event>, State>;
using Listener = std::function<void(const State& from, const Event& event, const State& to)>;

class StateMachine {
 public:
  StateMachine(State start, Table table, Listener listener = {});

  const State& state() const;
  bool can(const Event& event) const;
  bool fire(const Event& event);  // false: it does not fit, nothing changed

 private:
  State state_;
  Table table_;
  Listener listener_;
};

}  // namespace state_machine
