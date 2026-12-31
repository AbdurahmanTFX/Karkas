#pragma once
// What the code of a node may name without a word on its card (docs/adr/0125): the modules and headers its language or its system brings.
#include <string_view>

namespace kk::shop {

bool of_python(std::string_view module);   // "json", "os"; the first name of a dotted one
bool of_node(std::string_view module);     // "fs/promises", without "node:"
bool of_cpp(std::string_view header);      // "vector", "sys/socket.h", "windows.h"

}  // namespace kk::shop
