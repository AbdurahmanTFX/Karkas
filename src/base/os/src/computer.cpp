#include "kk/base/computer.hpp"

#include <array>
#include <cstdlib>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace kk::base {

std::string computer_name() {
#ifdef _WIN32
  const char* name = std::getenv("COMPUTERNAME");
  return name == nullptr ? "" : name;
#else
  std::array<char, 256> name{};
  return ::gethostname(name.data(), name.size() - 1) == 0 ? name.data() : "";
#endif
}

}  // namespace kk::base
