// Notes of version 0 are brought to version 2; notes of version 9 are refused.
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "migrations.hpp"

struct Notes {
  std::vector<std::string> notes;
  std::string language;
};

int main() {
  const migrations::Migrations<Notes> steps({
      [](const Notes& old) { return std::optional(Notes{old.notes, "en"}); },  // 1: notes know their language
      [](const Notes& old) {                                                   // 2: each note is a line with a mark
        Notes now = old;
        for (auto& note : now.notes) note = "- " + note;
        return std::optional(now);
      },
  });
  std::printf("today: %d\n", steps.today());
  const auto save = [](int version, const Notes& n) {
    std::printf("  saved as version %d: %s, %s, language %s\n", version, n.notes[0].c_str(), n.notes[1].c_str(), n.language.c_str());
    return true;
  };
  const auto r = steps.run(0, {{"bread", "tea"}, ""}, save);
  std::printf("done: %s\n", r.done ? "yes" : "no");
  std::printf("version 9 is refused: %s\n", steps.run(9, r.data, save).done ? "no" : "yes");
}
