// Three listeners, one of them fails, one leaves.
#include <cstdio>
#include <stdexcept>
#include <string>

#include "event_bus.hpp"

struct Saved {
  std::string name;
  int bytes;
};

int main() {
  event_bus::EventBus<Saved> bus;
  bus.on("saved", [](const Saved& file) { std::printf("  title bar: %s\n", file.name.c_str()); });
  bus.on("saved", [](const Saved& file) { throw std::runtime_error("no room for a copy of " + file.name); });
  const int last = bus.on("saved", [](const Saved& file) { std::printf("  list of files: %s, %d bytes\n", file.name.c_str(), file.bytes); });
  std::puts("saved notes.txt");
  for (const auto& error : bus.emit("saved", {"notes.txt", 120})) std::printf("  failed: %s\n", error.c_str());
  bus.off(last);
  std::puts("saved plan.txt");
  bus.emit("saved", {"plan.txt", 40});
}
