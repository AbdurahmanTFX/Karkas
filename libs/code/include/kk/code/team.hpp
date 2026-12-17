#pragma once
// Team mode through git (docs/adr/0065): a member's workspace is exported from the organizer's project and
// comes back as a git bundle of the member's commits; it is verified (only the member's files, a frozen
// boundary, the checks of the project with the change) and committed to the branch `integration` through an
// index of its own, never into the organizer's working tree.
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/core/team.hpp"

namespace kk::code {

struct ExportResult {
  std::size_t own_files = 0;   // files of the member's blocks
  std::size_t read_files = 0;  // read-only files (neighbours, context, project files, messages)
  core::Workspace manifest;
};

// A new workspace for `member` in `dest` (absent or empty): the member's subtrees, read-only what they rely
// on, the manifest, and a git repository with one commit tagged karkas-base.
kk::Result<ExportResult> export_workspace(const std::filesystem::path& root, const std::string& member, const std::filesystem::path& dest);
// Refreshes the read-only files and frozen files of an existing workspace, and its manifest; the member's own
// files stay. Returns how many files were written.
kk::Result<std::size_t> update_workspace(const std::filesystem::path& root, const std::string& member, const std::filesystem::path& dest);

// In a workspace: a bundle of everything (the member's commits since karkas-base); `file` empty = next to the
// workspace. Returns the file and the number of commits.
kk::Result<std::pair<std::filesystem::path, int>> submit_workspace(const std::filesystem::path& ws_root, const std::filesystem::path& file);

struct Verdict {
  std::string member, base, head;
  std::vector<std::pair<char, std::string>> changed;  // A / M / D, path
  std::vector<std::string> violations, warnings;
  int errors = 0;                  // of the checks of the project with the change
  std::filesystem::path clone;     // the member's repository, cloned from the bundle
  [[nodiscard]] bool ok() const { return violations.empty() && errors == 0; }
};
// `scratch` is an empty folder the caller removes afterwards.
kk::Result<Verdict> verify_bundle(const std::filesystem::path& root, const std::filesystem::path& bundle, const std::filesystem::path& scratch);
// Commits a verified bundle to refs/heads/integration (author: the member; committer: the organizer's git
// identity, or karkas). Returns the commit.
kk::Result<std::string> accept_bundle(const std::filesystem::path& root, const Verdict& v, const std::filesystem::path& scratch);

std::string verdict_text(const Verdict& v);
std::string verdict_json(const Verdict& v);

}  // namespace kk::code
