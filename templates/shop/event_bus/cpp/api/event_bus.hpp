#pragma once
// Hands events to those who listen to their topic, whatever a listener does meanwhile. No locks, no queue: emit() calls them.
#include <algorithm>
#include <exception>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace event_bus {

// Event: any type; the listeners get a reference to the one that was sent.
template <class Event>
class EventBus {
 public:
  using Listener = std::function<void(const Event&)>;

  // Its number, for off().
  int on(const std::string& topic, Listener listener) {
    entries_.push_back({++last_, topic, std::move(listener)});
    return last_;
  }

  // False: nobody has this number.
  bool off(int id) {
    return std::erase_if(entries_, [&](const Entry& e) { return e.id == id; }) > 0;
  }

  // The errors of the listeners.
  std::vector<std::string> emit(const std::string& topic, const Event& event) {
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

 private:
  struct Entry {
    int id;
    std::string topic;
    Listener listener;
  };

  bool listens(int id) const {
    return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.id == id; });
  }

  std::vector<Entry> entries_;
  int last_ = 0;
};

}  // namespace event_bus
