#include "undo.hpp"

#include <utility>

namespace undo {

History::History(State first, std::size_t limit) : limit_(limit) { states_.push_back(std::move(first)); }

void History::push(State state) {
  states_.resize(at_ + 1);
  states_.push_back(std::move(state));
  if (states_.size() > limit_ + 1) states_.erase(states_.begin());
  at_ = states_.size() - 1;
}

std::optional<State> History::undo() {
  if (at_ == 0) return std::nullopt;
  return states_[--at_];
}

std::optional<State> History::redo() {
  if (at_ + 1 == states_.size()) return std::nullopt;
  return states_[++at_];
}

const State& History::state() const { return states_[at_]; }

}  // namespace undo
