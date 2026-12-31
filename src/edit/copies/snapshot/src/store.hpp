#pragma once
// How a snapshot lies on the disk: S-0001.json names each file with its hash, objects/<hash> holds what is in it, once.
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "kk/edit/snapshot.hpp"

namespace kk::edit {

struct Kept {
  std::string hash;  // "" = a link
  std::uintmax_t size = 0;
  std::int64_t written = 0;  // the time of the file, in ticks of its clock
  bool runs = false;         // the x bit
  int mode = -1;             // the rights, for a file that has to be made again; -1 = not known
  std::string link;          // where a link points to
  [[nodiscard]] bool same(const Kept& o) const { return hash == o.hash && size == o.size && runs == o.runs && link == o.link; }
};

struct Manifest {
  Snapshot is;
  std::int64_t clock = 0;             // of the files, when they were read: one written later may have changed unseen
  std::map<std::string, Kept> files;  // by path
};

// A path that can be laid out again and stays in the folder it is laid into.
bool can_keep(const std::string& path);

class Store {
 public:
  explicit Store(fs::path folder) : folder_(std::move(folder)) {}
  [[nodiscard]] const fs::path& folder() const { return folder_; }
  [[nodiscard]] fs::path object(const Kept& k) const { return folder_ / "objects" / k.hash; }
  VoidResult prepare(const fs::path& root) const;           // the folder, for its owner alone
  [[nodiscard]] std::vector<std::string> ids() const;       // the oldest first
  [[nodiscard]] Result<Manifest> load(const std::string& id) const;
  // That one, or when it is gone the next there is: the first to go are those the next holds as they are.
  [[nodiscard]] Result<Manifest> load_or_next(const std::string& id) const;
  [[nodiscard]] bool has(const Kept& k) const;     // the copy is there, with the size it has to have
  [[nodiscard]] bool intact(const Kept& k) const;  // and its text is the one that was kept
  VoidResult save(const Manifest& m) const;
  VoidResult keep(const std::string& hash, const std::string& bytes) const;
  // Takes snapshots away until `most` are left, never `spare`, with what only they held: first those the next one holds as they are
  // (questions between two pieces of work), then the oldest.
  void shorten(std::size_t most, const std::string& spare) const;

 private:
  fs::path folder_;
};

}  // namespace kk::edit
