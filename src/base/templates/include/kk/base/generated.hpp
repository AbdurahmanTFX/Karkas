#pragma once
// Files Karkas makes from its templates or the cards: their mark, and what became of each.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::base {

// In a generated file: Karkas may write it again. Without it the file is the human's.
inline constexpr std::string_view kGeneratedMarker = "karkas:generated";

struct GenResult {
  std::vector<std::string> written;    // files created or changed (relative paths)
  std::vector<std::string> unchanged;  // files that already had this content
  std::vector<std::string> skipped;    // files of a person, left alone
  std::vector<std::string> removed;    // generated files that are no longer needed
  std::vector<std::string> problems;   // what a file should have been made from and cannot be read, each with the reason
};

// Writes `path` unless it has this content already, and names it in `out` (relative to `root`).
VoidResult write_generated(const std::filesystem::path& root, const std::filesystem::path& path, const std::string& content, GenResult& out);

}  // namespace kk::base
