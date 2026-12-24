#pragma once
#include <string>
#include <string_view>

namespace kk::agents {

// SHA-256 (FIPS 180-4) in lower case hex: the sums of a trial are checked with sha256sum too.
std::string sha256_hex(std::string_view text);

}  // namespace kk::agents
