#pragma once
// Keeps messages until their receiver has taken them, in their order, over a restart too. No locks.
//
// A message may arrive twice: when the program stops after the receiver took it and before that was stored. It has the same number then. The
// numbers begin at 1 again after a restart with nothing left: for a receiver that remembers them for longer put a mark of your own into the message.
#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace outbox {

template <class Body>
struct Message {
  int id;
  Body body;
  bool operator==(const Message&) const = default;
};

// Body: any type that can be copied; how it is written into a file is a matter of `store`.
template <class Body>
class Outbox {
 public:
  using Store = std::function<bool(const std::vector<Message<Body>>&)>;  // writes what waits; false: it could not
  using Deliver = std::function<bool(const Message<Body>&)>;             // true: the receiver has it

  // `stored`: what the last run left.
  explicit Outbox(Store store, std::vector<Message<Body>> stored = {}) : store_(std::move(store)), messages_(std::move(stored)) {
    for (const auto& m : messages_) last_ = std::max(last_, m.id);
  }

  // Its number; nothing when it could not be stored.
  std::optional<int> add(Body body) {
    messages_.push_back({last_ + 1, std::move(body)});
    if (!store_(messages_)) {
      messages_.pop_back();
      return std::nullopt;
    }
    return ++last_;
  }

  // How many were delivered; stops at the first that was not.
  int send(const Deliver& deliver) {
    int count = 0;
    while (!messages_.empty()) {
      const Message<Body> next = messages_.front();  // the receiver may add one
      if (!deliver(next)) break;
      messages_.erase(messages_.begin());
      ++count;
      store_(messages_);
    }
    return count;
  }

  std::size_t waiting() const { return messages_.size(); }

 private:
  Store store_;
  std::vector<Message<Body>> messages_;
  int last_ = 0;
};

}  // namespace outbox
