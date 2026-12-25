// An order from new to delivered; what does not fit is refused.
#include <cstdio>
#include <string>

#include "state_machine.hpp"

int main() {
  state_machine::StateMachine order("new", {{{"new", "pay"}, "paid"}, {{"new", "cancel"}, "cancelled"}, {{"paid", "send"}, "sent"}, {{"sent", "arrive"}, "delivered"}},
                                    [](const std::string& from, const std::string&, const std::string& to) { std::printf("  %s -> %s\n", from.c_str(), to.c_str()); });
  for (const char* event : {"send", "pay", "cancel", "send", "arrive"}) {
    std::printf("%s: %s\n", event, order.can(event) ? "moves" : "refused");
    order.fire(event);
  }
  std::printf("the order is %s\n", order.state().c_str());
}
