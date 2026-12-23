#include "event_bus.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace event_bus {

int EventBus::on(const std::string& topic, Listener listener) {
  entries_.push_back({++last_, topic, std::move(listener)});
  return last_;
}

bool EventBus::off(int id) {
  return std::erase_if(entries_, [&](const Entry& e) { return e.id == id; }) > 0;
}

std::vector<std::string> EventBus::emit(const std::string& topic, const Event& event) {
  std::vector<std::string> errors;
  const auto now = entries_;  // a listener may change the list
  for (const auto& e : now) {
    if (e.topic != topic || !listens(e.id)) continue;
    try {
      e.listener(event);
    } catch (const std::exception& error) {
      errors.emplace_back(error.what());
    } catch (...) {
      errors.emplace_back("unknown error");
    }
  }
  return errors;
}

bool EventBus::listens(int id) const {
  return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.id == id; });
}

}  // namespace event_bus
