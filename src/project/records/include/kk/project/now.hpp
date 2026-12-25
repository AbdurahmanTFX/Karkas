#pragma once
// What only the one who works knows about the state of the work (docs/adr/0087): the decisions of the user, what was
// tried and failed, the next step, the tasks finished. One line each in .karkas/now.ksl, added while the work goes on;
// Index::now() puts them next to what the program knows itself. Old lines drop out, so the file stays small.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::project {

struct NowNotes {
  std::vector<std::string> decided, tried, done;  // oldest first
  std::string next;
  std::int64_t since = 0;  // unix time of the last finished task (of the first line before that); 0 = no line yet
  [[nodiscard]] bool empty() const { return decided.empty() && tried.empty() && done.empty() && next.empty(); }
};

inline constexpr std::size_t kNowLineBytes = 240;  // a longer line is cut
inline constexpr std::size_t kNowKeep = 8;         // lines of decided and of tried
inline constexpr std::size_t kNowKeepDone = 3;

std::filesystem::path now_file(const std::filesystem::path& root);
// No file = no notes.
Result<NowNotes> load_now(const std::filesystem::path& root);
// Adds the lines of `add` (its `since` is not read): a line that is there already becomes the newest, `next` replaces
// the one before. `done` ends a task: what was tried for it and its next step go, the decisions stay.
Result<void> note_now(const std::filesystem::path& root, const NowNotes& add);

}  // namespace kk::project
