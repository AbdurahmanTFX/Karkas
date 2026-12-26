#pragma once
// RFC 1951, the other way: what any program packed.
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace kk::base {

// Nothing when `packed` is broken, does not end with its last byte, or unpacks to more than `most` bytes.
std::optional<std::string> inflate(std::string_view packed, std::size_t most);

}  // namespace kk::base
