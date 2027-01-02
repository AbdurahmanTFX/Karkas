#pragma once
// Tests that say nothing because no build compiles them (docs/adr/0123).
#include <filesystem>
#include <string>
#include <vector>

#include "compiled.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/project/config.hpp"

namespace kk::build {

// The C and C++ test files among `files` that neither the build nor the test command compiles; none when that is not known.
std::vector<std::string> left_out(const fs::path& root, const project::Config& cfg, const Compiled& compiled, const std::vector<analysis::CodeFile>& files);

}  // namespace kk::build
