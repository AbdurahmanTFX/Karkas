#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "kk/test/support.hpp"

namespace {

// The library of the tests is that of this repository, not the one that lies on the computer of whoever runs them (docs/adr/0105, 0116).
[[maybe_unused]] const int kLibrary = ::setenv("KARKAS_LIBRARY", KK_TEST_LIBRARY, 1);

}  // namespace
