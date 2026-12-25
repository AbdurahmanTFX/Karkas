#include "sessions.hpp"

#include <chrono>
#include <random>

namespace sessions {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string random_token() {
  std::random_device source;
  std::string token;
  while (token.size() < 64) {
    auto bits = source();
    for (int i = 0; i < 8; ++i, bits >>= 4) token += "0123456789abcdef"[bits & 15u];
  }
  return token;
}

}  // namespace sessions
