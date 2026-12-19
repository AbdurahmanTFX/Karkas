#pragma once
// Programs that are only there to be found.
#include <filesystem>

#include "kk/test/support.hpp"

namespace kk::test {

// The end of a program's name on this system.
#ifdef _WIN32
constexpr const char* kExe = ".exe";
#else
constexpr const char* kExe = "";
#endif

inline std::filesystem::path make_program(const std::filesystem::path& p) {
  test::write(p, "#!/bin/sh\n");
  std::filesystem::permissions(p, std::filesystem::perms::owner_all);
  return p;
}

}  // namespace kk::test
