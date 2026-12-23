#pragma once
// Keeps messages until their receiver has taken them, in their order, over a restart too. No locks.
//
// A message may arrive twice: when the program stops after the receiver took it and before that was stored. Its number tells.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace outbox {

struct Message {
  int id = 0;
  std::string text;  // put the type of your project here
  bool operator==(const Message&) const = default;
};
using Store = std::function<bool(const std::vector<Message>&)>;  // writes what waits; false: it could not
using Deliver = std::function<bool(const Message&)>;             // true: the receiver has it

class Outbox {
 public:
  explicit Outbox(Store store, std::vector<Message> stored = {});  // `stored`: what the last run left

  std::optional<int> add(std::string text);  // its number; nothing when it could not be stored
  int send(const Deliver& deliver);          // how many were delivered; stops at the first that was not
  std::size_t waiting() const;

 private:
  Store store_;
  std::vector<Message> messages_;
  int last_ = 0;
};

}  // namespace outbox
