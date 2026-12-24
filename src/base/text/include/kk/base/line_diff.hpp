#pragma once
// What changed between two texts, line by line.
#include <cstddef>
#include <string>
#include <string_view>

namespace kk::base {

// The lines that went ("-") and the ones that came ("+"), with `context` lines around them (" ") and their places ("@@ -3,4 +3,5 @@"), as
// `diff -u` writes them without the names of the files. "" when no line differs.
std::string line_diff(std::string_view before, std::string_view after, std::size_t context = 3);

}  // namespace kk::base
