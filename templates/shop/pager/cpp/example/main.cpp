// Pages of two; between the first and the second page one item goes and another one comes.
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "pager.hpp"

struct Note {
  int number;
  std::string text;
};

int main() {
  std::vector<Note> notes = {{1, "bread"}, {3, "tea"}, {4, "salt"}, {6, "jam"}, {8, "milk"}};
  std::optional<int> after;
  do {
    const auto found = pager::page(notes, &Note::number, after, 2);
    for (const auto& note : found.items) std::printf("%s ", note.text.c_str());
    std::puts(found.next ? "| there is more" : "| the last page");
    if (!after) {
      notes.front() = {2, "sugar"};
      std::puts("  bread went, sugar came");
    }
    after = found.next;
  } while (after);
}
