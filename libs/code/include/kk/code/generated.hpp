#pragma once
// Files Karkas makes from its templates or the cards: their mark, and what became of each.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/error.hpp"

namespace kk::code {

// In a generated file: Karkas may write it again. Without it the file is the human's.
inline constexpr std::string_view kGeneratedMarker = "karkas:generated";

struct GenResult {
  std::vector<std::string> written;    // files created or changed (relative paths)
  std::vector<std::string> unchanged;  // files that already had this content
  std::vector<std::string> skipped;    // hand-written files left alone
  std::vector<std::string> removed;    // generated files that are no longer needed
};

// Writes `path` unless it has this content already, and names it in `out` (relative to `root`).
kk::VoidResult write_generated(const std::filesystem::path& root, const std::filesystem::path& path, const std::string& content, GenResult& out);

}  // namespace kk::code
