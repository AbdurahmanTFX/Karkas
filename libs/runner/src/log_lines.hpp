#pragma once
// Lines of a build or test log.
#include <filesystem>
#include <string>

namespace kk::runner {

// A line of a tool's output with the paths under `root` made relative to it. Compilers and CMake write C:/p/a.cpp on
// Windows too, other programs C:\p\a.cpp (docs/adr/0084).
std::string without_root(std::string line, const std::filesystem::path& root);

}  // namespace kk::runner
