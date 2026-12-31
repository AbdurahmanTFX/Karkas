#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace kk::build {

// "a, b, c and 4 more"
std::string several(const std::vector<std::string>& names, std::size_t most = 6);

}  // namespace kk::build
