#pragma once
// The lines a program built with --coverage ran.
#include <filesystem>
#include <string>
#include <string_view>

#include "kk/base/error.hpp"
#include "kk/build/rig.hpp"

namespace kk::build {

// `counts`: the folder the counters were written to (GCOV_PREFIX), under the paths of the object files from `above` on, or from a few folders
// before it.
Result<RanLines> lines_of_run(const std::filesystem::path& counts, const std::filesystem::path& above, const std::filesystem::path& tree, const std::filesystem::path& build);

// No function in a file of counters was entered: there is nothing to report on. False when it cannot be read.
bool nothing_ran(std::string_view counters);

}  // namespace kk::build
