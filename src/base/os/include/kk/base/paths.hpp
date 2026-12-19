#pragma once
// Path and file utilities.
#include <filesystem>
#include <string>
#include <string_view>

#include "kk/base/error.hpp"

namespace kk::base {

namespace fs = std::filesystem;

fs::path normalize(const fs::path& p);  // weakly_canonical, lexically normal
// True if `p` is `root` or inside it (both normalized; symlinks resolved).
bool is_within(const fs::path& root, const fs::path& p);
std::string rel_str(const fs::path& root, const fs::path& p);  // generic, '/' separators

Result<std::string> read_file(const fs::path& p);
// Atomic write: temp file in the same directory + rename. Creates parent dirs.
VoidResult write_file(const fs::path& p, std::string_view content);
VoidResult append_file(const fs::path& p, std::string_view content);

// The running executable. After a rebuild replaced it, /proc/self/exe reads "<path> (deleted)":
// the new file at <path> is taken then (bugs.txt 9). "" when it cannot be found.
fs::path self_executable();

}  // namespace kk::base
