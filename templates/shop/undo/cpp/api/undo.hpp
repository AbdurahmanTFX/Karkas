#pragma once
// Goes back and forth through the states of a document. No locks.
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace undo {

// State: any type that can be copied. It is kept whole: make a large document a std::shared_ptr<const Document>, what did not change is shared.
template <class State>
class History {
 public:
  // `limit`: steps back that are possible.
  explicit History(State first, std::size_t limit = 100) : limit_(limit) { states_.push_back(std::move(first)); }

  // The document changed to this.
  void push(State state) {
    states_.erase(states_.begin() + static_cast<std::ptrdiff_t>(at_) + 1, states_.end());
    states_.push_back(std::move(state));
    if (states_.size() > limit_ + 1) states_.erase(states_.begin());
    at_ = states_.size() - 1;
  }

  // The state before; nothing when there is none.
  std::optional<State> undo() {
    if (at_ == 0) return std::nullopt;
    return states_[--at_];
  }

  // The state that was undone last; nothing when there is none.
  std::optional<State> redo() {
    if (at_ + 1 == states_.size()) return std::nullopt;
    return states_[++at_];
  }

  // Of now.
  const State& state() const { return states_[at_]; }

 private:
  std::size_t limit_;
  std::vector<State> states_;
  std::size_t at_ = 0;
};

}  // namespace undo
