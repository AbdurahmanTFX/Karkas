#pragma once
// Path and file utilities.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::base {

namespace fs = std::filesystem;

fs::path normalize(const fs::path& p);  // weakly_canonical, lexically normal
// True if `p` is `root` or inside it (both normalized; symlinks resolved).
bool is_within(const fs::path& root, const fs::path& p);
std::string rel_str(const fs::path& root, const fs::path& p);  // generic, '/' separators

// A picture named in a text for an MCP client (docs/adr/0093): a line "[image] <absolute path>".
inline constexpr std::string_view kImageLine = "[image] ";
// The pictures such lines of `text` name that may go out: existing .png, .jpg and .jpeg files under
// <project>/.karkas/design/, in order, each once.
std::vector<fs::path> design_images(std::string_view text, const fs::path& project);

Result<std::string> read_file(const fs::path& p);
// Atomic write: temp file in the same directory + rename. Creates parent dirs.
VoidResult write_file(const fs::path& p, std::string_view content);
// A folder with all that is in it, files that may only be read too: git keeps its objects so, and Windows deletes no such file.
void remove_tree(const fs::path& dir);
VoidResult append_file(const fs::path& p, std::string_view content);
// A new empty folder among the temporary files that only this user may open, under a name nobody can guess; "" when there is no place.
fs::path private_folder(std::string_view what);

// The running executable. After a rebuild replaced it, /proc/self/exe reads "<path> (deleted)":
// the new file at <path> is taken then (bugs.txt 9). "" when it cannot be found.
fs::path self_executable();

}  // namespace kk::base
