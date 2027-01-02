#pragma once
// Facts of C and C++ by tree-sitter (8.1): #include directives, declarations of api/ files (classes, structs, enums,
// aliases, functions, methods with parameter counts and signatures), function definitions and called names in other files.
#include <string_view>

#include "kk/analysis/analyzer.hpp"

namespace kk::analysis {

// `api`: the file is the contract of its block; what it declares is exported. `file`: its name, which says whether it is C or C++;
// a header, or one without a name, is asked by what it holds. `build`: what the build says goes before both (docs/adr/0133); its macros hide no
// branch of an #if, they only help where the parser loses its way without them.
FileFacts analyze_cpp(std::string_view content, bool api, std::string_view file = {}, const FileBuild* build = nullptr);

}  // namespace kk::analysis
