#include <doctest/doctest.h>

#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/code_files.hpp"
#include "kk/index/index.hpp"
#include "kk/index/views.hpp"
#include "kk/test/support.hpp"
#include "kk/test/broken.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("drift D07: generated CMakeLists.txt edited by hand or stale") {
  Broken p;
  p.edit("CMakeLists.txt", "enable_testing()", "enable_testing()\nadd_compile_options(-O3)");
  auto d = p.with("D07");
  REQUIRE(d.size() == 1);
  CHECK(d[0].severity == 'E');
  auto s = core::load_schema(p.path());
  REQUIRE(code::write_cmake(*s));
  CHECK(p.with("D07").empty());
  p.edit("blocks/dsp/gain/block.ksl", "use     shared.types", "use     shared.types\nuse     shared.log");
  auto stale = p.with("D07");
  REQUIRE(stale.size() == 1);
  CHECK(stale[0].severity == 'W');
}
