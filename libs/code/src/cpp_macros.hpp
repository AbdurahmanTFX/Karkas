#pragma once
#include <string>
#include <string_view>

namespace kk::code {

// C and C++ as the parser can read them. To it LIB_API of "LIB_API int f(void)" is the type and of "class LIB_API Ring { ... }" the name,
// and a "/*" in the value of a macro ends that value: such macros and comments are blanks. Every place stays where it was.
std::string plain_cpp(std::string_view content);
std::string plain_cpp_version();  // part of the analyzer's version: another one reads the files again

}  // namespace kk::code
