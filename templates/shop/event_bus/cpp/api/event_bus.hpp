#pragma once
// Hands events to those who listen to their topic, whatever a listener does meanwhile. No locks, no queue: emit() calls them.
#include <functional>
#include <string>
#include <vector>

namespace event_bus {

using Event = std::string;  // put the type of your project here
using Listener = std::function<void(const Event&)>;

class EventBus {
 public:
  int on(const std::string& topic, Listener listener);  // its number, for off()
  bool off(int id);                                     // false: nobody has this number
  std::vector<std::string> emit(const std::string& topic, const Event& event);  // the errors of the listeners

 private:
  struct Entry {
    int id;
    std::string topic;
    Listener listener;
  };
  bool listens(int id) const;

  std::vector<Entry> entries_;
  int last_ = 0;
};

}  // namespace event_bus
