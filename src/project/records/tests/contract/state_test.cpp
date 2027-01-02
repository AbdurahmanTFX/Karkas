#include "kk/project/state.hpp"

#include <doctest/doctest.h>

#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("state: a failed test or a review that says bytes that are no UTF-8 is kept") {
  const test::TempDir d{"state_bytes"};
  project::StateStore store(d.path());
  project::TestResult r;
  r.block = "ring";
  r.failures = {"ring_test.cpp:4: expected \"caf\xe9\""};  // a source file in an old encoding
  REQUIRE(store.record_tests({r}));
  REQUIRE(store.mark_review("ring", "caf\xe9 is gone"));
  const auto kept = store.load();
  REQUIRE(kept);
  CHECK(kept->tests.at("ring").failures.at(0) == "ring_test.cpp:4: expected \"caf\xef\xbf\xbd\"");
  CHECK(kept->review.at("ring") == "caf\xef\xbf\xbd is gone");
}
