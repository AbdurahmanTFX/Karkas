#include <doctest/doctest.h>

#include "kk/core/text.hpp"
#include "kk/index/index.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("code_of: one function of a block with its file and lines, the definition before the declaration") {
  test::FixtureCopy p{"wavkit"};
  test::write(p / "blocks/stream/ring/impl/extra.cpp", "int helper(int a) {\n  return a;\n}\n\nint second() { return helper(1); }\n");
  auto i = index::Index::open(p.path());
  REQUIRE(i);
  REQUIRE((*i)->update());
  auto one = (*i)->code_of("stream.ring", "helper");
  REQUIRE(one);
  CHECK(*one == "blocks/stream/ring/impl/extra.cpp:1-3\nint helper(int a) {\n  return a;\n}\n");
  // A group: the blocks inside it are searched too.
  CHECK((*i)->code_of("stream", "helper"));
  // Without a name: what there is, no code.
  auto list = (*i)->code_of("stream.ring", "");
  REQUIRE(list);
  CHECK(core::contains(*list, "blocks/stream/ring/impl/extra.cpp"));
  CHECK_FALSE(core::contains(*list, "return a"));
  // What is not there is said, not guessed.
  auto none = (*i)->code_of("stream.ring", "nothing_like_it");
  REQUIRE_FALSE(none);
  CHECK(core::contains(none.error().message, "stream.ring"));
  CHECK_FALSE((*i)->code_of("no.block", "helper"));
}
