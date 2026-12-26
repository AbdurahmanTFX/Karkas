#pragma once
// Sums and signatures (docs/adr/0105): is this text, byte for byte, the one that was published. Ed25519 by Monocypher; keys, sums and
// signatures are written in small hexadecimal digits.
#include <string>
#include <string_view>

#include "kk/base/error.hpp"

namespace kk::base {

std::string sha256_hex(std::string_view text);

// A new key to sign with, from the random numbers of the system: 64 digits. Who knows it can sign.
std::string new_secret();
Result<std::string> public_key(std::string_view secret);  // the one others check with; 64 digits
Result<std::string> sign(std::string_view secret, std::string_view text);  // 128 digits
// False also for a key or a signature that is none.
bool signed_by(std::string_view key, std::string_view text, std::string_view signature);

}  // namespace kk::base
