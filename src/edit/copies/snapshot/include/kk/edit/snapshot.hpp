#pragma once
// The project as it was before each task (docs/adr/0122): taken without a model, kept outside the project, so nothing the work does to the
// project reaches it. One step brings it back, and that step can be taken back too.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

struct Snapshot {
  std::string id;     // "S-0001"
  std::string label;  // what was asked for right after it
  std::string chat;   // the session it was taken for; "" = none
  std::string back_to;  // it holds what an undo took away, and that undo went back to this one; "" = an ordinary one
  std::int64_t at = 0;  // unix time
  std::size_t files = 0;
  std::vector<std::string> left_out;  // too big to be kept, or nobody may read them
};

struct Changed {
  std::vector<std::string> added, edited, removed;  // from the root of the project, sorted
  [[nodiscard]] bool empty() const { return added.empty() && edited.empty() && removed.empty(); }
  [[nodiscard]] std::size_t count() const { return added.size() + edited.size() + removed.size(); }
};

struct Restored {
  std::string from;    // the snapshot that is the project now
  std::string before;  // the one of what was there: the way back
  Changed files;       // what the project had more, other and less than the snapshot
  std::vector<std::string> untouched;  // no snapshot can hold them: as they are, whatever became of them
};

inline constexpr std::size_t kMostSnapshots = 20;
inline constexpr std::uintmax_t kLargestKept = 50u << 20;

// What git does not leave out, with the cards and tickets; what the window remembers of itself is no part of it. A project nothing changed
// in gives the last one again (with the new label), unless another chat asks.
Result<Snapshot> take_snapshot(const fs::path& root, const std::string& label, const std::string& chat = {});
Result<std::vector<Snapshot>> snapshots(const fs::path& root);  // the newest first
// Of a snapshot that is gone the next one there is speaks: questions between two pieces of work are the first to go.
Result<Changed> changed_since(const fs::path& root, const std::string& id);
// The snapshot a plain undo goes to: the newest one the project differs from, of those no undo went past. "" = there is none.
Result<std::string> undo_target(const fs::path& root);
// Makes the project what it was. Before that it is kept as it is; when that cannot be done, nothing is changed.
Result<Restored> restore(const fs::path& root, const std::string& id);
// The files of a snapshot laid into an empty folder.
VoidResult write_out(const fs::path& root, const std::string& id, const fs::path& to);
// Whether a file can make the program another one: no text about it (README.md, docs/, TODO.txt) and none of the records under .karkas/.
bool is_of_the_program(std::string_view path);
// Another text once a file of the program is another, was added or is gone.
Result<std::string> fingerprint(const fs::path& root);
// The folder of the snapshots of this project, in the data folder of the user.
fs::path snapshot_folder(const fs::path& root);

}  // namespace kk::edit
