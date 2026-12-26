#pragma once
// A block of Karkas beside code that has a CMakeLists.txt of its own gets into the program (docs/adr/0121): its files and the api/ folders
// they include are written behind the target that compiles its callers.
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kk::build {

// What was written into which list, as it stands there: a source, or an api/ folder with " (headers)" behind it.
using Entered = std::vector<std::pair<std::filesystem::path, std::string>>;
// Of `files` (from the root) those of blocks beside the imported code that no target compiles, and of the blocks these use. Nothing is written
// where it cannot be told which target they belong to.
Entered enter_blocks(const std::filesystem::path& root, const std::vector<std::string>& files);

}  // namespace kk::build
