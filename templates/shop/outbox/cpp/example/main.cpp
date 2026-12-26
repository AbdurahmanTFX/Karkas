// The network breaks after the first message; after a restart the rest goes.
#include <cstdio>
#include <string>
#include <vector>

#include "outbox.hpp"

struct Note {
  std::string to, text;
};

int main() {
  std::vector<outbox::Message<Note>> disk;
  const auto store = [&disk](const auto& messages) {
    disk = messages;  // a program writes a file here
    return true;
  };
  int left = 1;
  const auto deliver = [&left](const outbox::Message<Note>& m) {
    const bool taken = left-- > 0;
    std::printf("  %d to %s, %s: %s\n", m.id, m.body.to.c_str(), m.body.text.c_str(), taken ? "taken" : "no network");
    return taken;
  };
  {
    outbox::Outbox<Note> box(store);
    box.add({"ann", "hello"});
    box.add({"bob", "are you there?"});
    box.add({"ann", "bye"});
    std::printf("sent: %d\n", box.send(deliver));
    std::printf("waiting: %zu\n", box.waiting());
  }
  std::puts("the program starts again");
  left = 99;
  outbox::Outbox<Note> box(store, disk);
  std::printf("sent: %d\n", box.send(deliver));
}
