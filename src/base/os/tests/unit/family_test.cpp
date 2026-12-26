#ifndef _WIN32
#include "../../src/family.hpp"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <doctest/doctest.h>

#include <fstream>
#include <string>

using namespace kk;

TEST_CASE("family: a program that ends between the opening and the reading of its line in /proc does no harm (T-0026)") {
  const auto child = ::fork();
  REQUIRE(child >= 0);
  if (child == 0) {
    ::pause();
    ::_exit(0);
  }
  const auto path = "/proc/" + std::to_string(child) + "/stat";
  std::ifstream alive(path);
  CHECK(base::text_of_proc(alive).starts_with(std::to_string(child) + " ("));
  std::ifstream ended(path);
  REQUIRE(ended);
  ::kill(child, SIGKILL);
  REQUIRE(::waitpid(child, nullptr, 0) == child);
  CHECK(base::text_of_proc(ended).empty());
}
#endif
