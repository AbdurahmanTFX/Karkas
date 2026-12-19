#pragma once
#include <filesystem>
#include <string>

#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

namespace kk::test {

// A stand-in for a client's command line that runs on Linux and Windows alike.
inline std::filesystem::path stand_in(const std::filesystem::path& stem, const std::string& sh, const std::string& cmd) {
#ifdef _WIN32
  (void)sh;
  auto p = stem;
  p += ".cmd";
  test::write(p, core::replace_all("@echo off\n" + cmd, "\n", "\r\n"));
#else
  (void)cmd;
  auto p = stem;
  p += ".sh";
  test::write(p, "#!/bin/sh\n" + sh);
  std::filesystem::permissions(p, std::filesystem::perms::owner_all);
#endif
  return p;
}

}  // namespace kk::test
