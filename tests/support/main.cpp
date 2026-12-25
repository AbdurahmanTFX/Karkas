#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "kk/test/support.hpp"

namespace {

// Blocks from the internet that lie on the computer of whoever runs the tests are none of their business (docs/adr/0105).
[[maybe_unused]] const int kNoLibrary = ::setenv("KARKAS_LIBRARY", KK_TEST_TMP "/no-library", 1);

}  // namespace
