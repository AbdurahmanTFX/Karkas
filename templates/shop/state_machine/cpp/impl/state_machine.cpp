#include "state_machine.hpp"

namespace state_machine {

StateMachine::StateMachine(State start, Table table, Listener listener)
    : state_(std::move(start)), table_(std::move(table)), listener_(std::move(listener)) {}

const State& StateMachine::state() const { return state_; }

bool StateMachine::can(const Event& event) const { return table_.contains({state_, event}); }

bool StateMachine::fire(const Event& event) {
  const auto it = table_.find({state_, event});
  if (it == table_.end()) return false;
  const State from = state_;
  state_ = it->second;
  if (listener_) listener_(from, event, it->second);
  return true;
}

}  // namespace state_machine
