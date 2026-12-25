#pragma once
// Facts of C and C++ by tree-sitter (8.1): #include directives, declarations of api/ files (classes, structs, enums,
// aliases, functions, methods with parameter counts and signatures), function definitions and called names in other files.
#include <string_view>

#include "kk/analysis/analyzer.hpp"

namespace kk::analysis {

// `api`: the file is the contract of its block; what it declares is exported.
FileFacts analyze_cpp(std::string_view content, bool api);

}  // namespace kk::analysis
