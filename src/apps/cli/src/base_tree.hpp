#pragma once
// The project as a commit has it (docs/adr/0054), for `karkas check --base` and `karkas spec review`.
#include <map>
#include <string>
#include <vector>

#include "app.hpp"
#include "kk/base/error.hpp"

namespace kk::cli {

// git in `dir`: its output, or what it said when it failed.
Result<std::string> git_out(const fs::path& dir, std::vector<std::string> args, std::map<std::string, std::string> env = {});

// The files of a commit in a temporary folder, through an index file of its own: the repository's index,
// working tree and worktree list are not touched. Removed when it goes out of scope.
struct BaseTree {
  fs::path dir;    // the temporary folder
  fs::path root;   // the project's root in it
  std::string commit;
  BaseTree() = default;
  BaseTree(const BaseTree&) = delete;
  BaseTree& operator=(const BaseTree&) = delete;
  ~BaseTree();
  // The commit has the project: a base before it came has none.
  [[nodiscard]] bool has_project() const { return fs::exists(root / "project.ksl"); }
};
VoidResult checkout_base(const fs::path& root, const std::string& ref, BaseTree& out);

}  // namespace kk::cli
