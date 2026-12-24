#include "outbox.hpp"

#include <algorithm>
#include <utility>

namespace outbox {

Outbox::Outbox(Store store, std::vector<Message> stored) : store_(std::move(store)), messages_(std::move(stored)) {
  for (const auto& m : messages_) last_ = std::max(last_, m.id);
}

std::optional<int> Outbox::add(std::string text) {
  messages_.push_back({last_ + 1, std::move(text)});
  if (!store_(messages_)) {
    messages_.pop_back();
    return std::nullopt;
  }
  return ++last_;
}

int Outbox::send(const Deliver& deliver) {
  int count = 0;
  while (!messages_.empty()) {
    const Message next = messages_.front();  // the receiver may add one
    if (!deliver(next)) break;
    messages_.erase(messages_.begin());
    ++count;
    store_(messages_);
  }
  return count;
}

std::size_t Outbox::waiting() const { return messages_.size(); }

}  // namespace outbox
