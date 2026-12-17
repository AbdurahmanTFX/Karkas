#pragma once
// The states before the last changes, for Undo: the newest last, at most `cap` of them (the oldest go first).
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace kk::gui {

template <class T>
class History {
 public:
  explicit History(std::size_t cap = 100) : cap_(cap) {}
  void push(T before) {
    if (cap_ == 0) return;
    if (states_.size() == cap_) states_.erase(states_.begin());
    states_.push_back(std::move(before));
  }
  // The state before the last change, taken off the history; nullopt when there is none.
  std::optional<T> undo() {
    if (states_.empty()) return std::nullopt;
    T s = std::move(states_.back());
    states_.pop_back();
    return s;
  }
  [[nodiscard]] bool empty() const { return states_.empty(); }
  [[nodiscard]] std::size_t size() const { return states_.size(); }
  void clear() { states_.clear(); }

 private:
  std::size_t cap_;
  std::vector<T> states_;
};

}  // namespace kk::gui
