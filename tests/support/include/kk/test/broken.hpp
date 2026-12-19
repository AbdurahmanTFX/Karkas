#pragma once
// The reference project, broken on purpose and checked again.
#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <vector>

#include "kk/code/drift.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

namespace kk::test {

// A fresh copy of the reference project; every D check gets its own deliberately
// broken variant (stage 5 acceptance).
struct Broken : test::FixtureCopy {
  Broken() : FixtureCopy("wavkit") {}
  std::vector<core::Issue> drift() {
    auto s = core::load_schema(path());
    REQUIRE(s);
    return code::check_drift(*s);
  }
  std::vector<core::Issue> with(std::string_view code) {
    std::vector<core::Issue> out;
    for (auto& i : drift()) {
      if (i.code == code) out.push_back(i);
    }
    return out;
  }
  void edit(const char* rel, std::string_view from, std::string_view to) {
    auto p = path() / rel;
    auto t = test::read(p);
    REQUIRE_MESSAGE(core::contains(t, from), rel << " does not contain " << from);
    test::write(p, core::replace_all(t, from, to));
  }
};

}  // namespace kk::test
