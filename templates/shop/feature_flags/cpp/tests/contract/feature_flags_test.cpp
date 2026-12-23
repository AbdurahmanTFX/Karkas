#include <doctest/doctest.h>

#include <vector>

#include "feature_flags.hpp"

using feature_flags::FeatureFlags;

namespace {

int count(const FeatureFlags& flags, const std::string& flag, int users = 2000) {
  int n = 0;
  for (int i = 0; i < users; ++i) n += flags.enabled(flag, "user" + std::to_string(i)) ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("feature_flags.G1 nothing at 0 and all at 1") {
  FeatureFlags flags;
  flags.set("a", 0);
  CHECK(count(flags, "a") == 0);
  flags.set("a", 1);
  CHECK(count(flags, "a") == 2000);
  CHECK(flags.enabled("a"));
}

TEST_CASE("feature_flags.G1 a share of the users is about that share") {
  FeatureFlags flags;
  for (const double share : {0.1, 0.5, 0.9}) {
    flags.set("a", share);
    CHECK(count(flags, "a") > 2000 * share - 80);
    CHECK(count(flags, "a") < 2000 * share + 80);
  }
}

TEST_CASE("feature_flags.G1 two flags choose different users") {
  FeatureFlags flags;
  flags.set("a", 0.5);
  flags.set("b", 0.5);
  int both = 0;
  for (int i = 0; i < 2000; ++i) both += flags.enabled("a", std::to_string(i)) && flags.enabled("b", std::to_string(i)) ? 1 : 0;
  CHECK(both > 400);
  CHECK(both < 600);
}

TEST_CASE("feature_flags.G2 a user gets the same answer in every process") {
  FeatureFlags flags;
  std::string in;
  flags.set("new_editor", 0.3);
  for (const char* user : {"ann", "bob", "cyd", "dan", "eve", "Анна"}) in += flags.enabled("new_editor", user) ? 'x' : '-';
  CHECK(in == "x--x--");
  const double place = 0x1125ed6f / 4294967296.0;  // of ann: a share that ends there leaves them out
  flags.set("new_editor", place);
  CHECK_FALSE(flags.enabled("new_editor", "ann"));
  flags.set("new_editor", place + 1 / 4294967296.0);
  CHECK(flags.enabled("new_editor", "ann"));
}

TEST_CASE("feature_flags.G2 who is in stays in when the share grows") {
  FeatureFlags flags;
  std::vector<bool> before(200, false);
  for (const double share : {0.1, 0.2, 0.6, 0.95}) {
    flags.set("a", share);
    for (std::size_t i = 0; i < before.size(); ++i) {
      const bool now = flags.enabled("a", std::to_string(i));
      CHECK((now || !before[i]));
      before[i] = now;
    }
  }
}

TEST_CASE("feature_flags.G3 a flag nobody set is off") {
  FeatureFlags flags;
  CHECK(count(flags, "a") == 0);
  flags.set("ab", 1);
  CHECK(count(flags, "a") == 0);
  flags.set("a", 1);
  CHECK(count(flags, "a") == 2000);
}
