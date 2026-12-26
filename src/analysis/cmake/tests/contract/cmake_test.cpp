#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/cmake.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

project::Schema schema_of(const std::filesystem::path& p) {
  auto s = project::load_schema(p);
  REQUIRE(s);
  return *s;
}

}  // namespace

TEST_CASE("cmake: Karkas writes the build of blocks of its own, never the one of imported code") {
  test::TempDir d{"whose"};
  const auto generates = [&] { return analysis::generates_cmake(schema_of(d.path())); };
  test::write(d / "project.ksl", "@project p\nlang cpp\n");
  CHECK(generates());  // a new project
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind    entry\nthread  main\nfiles   src/main.c\n");
  test::write(d / "src/main.c", "int main(void) { return 0; }\n");
  CHECK_FALSE(generates());  // a Makefile or something else builds it
  test::write(d / "CMakeLists.txt", analysis::gen_cmake(schema_of(d.path())));
  CHECK_FALSE(generates());  // what an older Karkas left there changes nothing
  test::write(d / "blocks/sum/block.ksl", "@block sum\npurpose adds\nkind    leaf\nthread  any\n");
  CHECK(generates());  // a block of its own beside the imported ones
  test::write(d / "CMakeLists.txt", "project(own C)\n");
  CHECK_FALSE(generates());
  test::write(d / "project.ksl", "@project p\nlang python\n");
  test::write(d / "CMakeLists.txt", analysis::gen_cmake(schema_of(d.path())));
  CHECK_FALSE(generates());
}

TEST_CASE("gen cmake: deterministic, one target per block, links from the schema (5.5)") {
  test::FixtureCopy p("wavkit");
  auto s = schema_of(p.path());
  auto a = analysis::gen_cmake(s);
  CHECK(a == analysis::gen_cmake(s));
  CHECK(a == test::read(p / "CMakeLists.txt"));  // the fixture holds the generated file
  auto h = analysis::cmake_hashes(a);
  CHECK(h.generated);
  CHECK(h.declared == h.actual);
  CHECK(base::contains(a, "add_library(stream_ring STATIC ${_src})"));
  CHECK(base::contains(a, "target_link_libraries(stream_ring PRIVATE shared_probe shared_types stream_pump)"));
  CHECK(base::contains(a, "add_library(shared_types INTERFACE)"));
  CHECK(base::contains(a, "add_library(dsp INTERFACE)"));
  CHECK(base::contains(a, "target_link_libraries(dsp INTERFACE dsp_chain dsp_echo dsp_gain dsp_lowpass)"));
  CHECK(base::contains(a, "add_test(NAME stream.ring/contract COMMAND stream_ring_tests \"-sf=*?tests?contract?*\")"));
  CHECK(base::contains(a, "set_tests_properties(stream.ring/contract PROPERTIES LABELS \"stream.ring;stream\")"));
  CHECK(base::contains(a, "add_executable(app ${_app})"));
  CHECK(base::contains(a, "OUTPUT_NAME wavkit"));
  CHECK(base::contains(a, "add_test(NAME dsp/integration COMMAND dsp_integration)"));
  CHECK(base::contains(a, "include(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/user.cmake\" OPTIONAL)"));
}

TEST_CASE("gen cmake: a block of the library may need a library from outside, a project without one reads nothing (ADR 0104)") {
  test::TempDir d("cmake");
  test::write(d / "project.ksl", "@project prices\nlang    cpp\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  const auto text = [&] {
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    return analysis::gen_cmake(*s);
  };
  CHECK_FALSE(base::contains(text(), "cmake/library.cmake"));
  test::write(d / "blocks/cache/block.ksl", "@block cache\npurpose keeps values\nkind    leaf\nthread  any\norigin  shop:cache@1\n");
  const auto with = text();
  const auto library = with.find("include(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/library.cmake\" OPTIONAL)");
  REQUIRE(library != std::string::npos);
  CHECK(library < with.find("cmake/user.cmake\" OPTIONAL"));  // a person has the last word
}

TEST_CASE("gen cmake: a tests/ folder holding only .gitkeep gives no test program and no empty test") {
  test::FixtureCopy p("wavkit");
  // mix has tests/unit/.gitkeep and one contract test: a contract test, no unit test.
  auto a = analysis::gen_cmake(schema_of(p.path()));
  CHECK(base::contains(a, "add_test(NAME mix/contract COMMAND mix_tests"));
  CHECK_FALSE(base::contains(a, "add_test(NAME mix/unit"));
  std::filesystem::remove(p / "blocks/mix/tests/contract/mix_contract.cpp");
  auto b = analysis::gen_cmake(schema_of(p.path()));
  CHECK_FALSE(base::contains(b, "mix_tests"));
  // Every glob covers the extensions has_cpp counts.
  CHECK(base::contains(b, "/blocks/stream/ring/tests/*.cc\""));
  CHECK(base::contains(b, "/blocks/stream/ring/impl/*.cxx\""));
}

TEST_CASE("cmake: the targets of some blocks in the generated CMake, none for a group or a block without one (ADR 0083)") {
  test::FixtureCopy p("wavkit");
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  const auto cm = analysis::gen_cmake(*s);
  CHECK(analysis::cmake_targets_of(*s, cm, {"mix"}) == std::vector<std::string>{"mix", "mix_tests"});
  CHECK(analysis::cmake_targets_of(*s, cm, {"dsp.chain", "mix"}) == std::vector<std::string>{"dsp_chain", "dsp_chain_tests", "mix", "mix_tests"});
  CHECK(analysis::cmake_targets_of(*s, cm, {"dsp"}).empty());      // a group: its tests are its children's
  // A header-only shared block is an INTERFACE library, no target a build can name: only its tests are built.
  CHECK(base::contains(cm, "add_library(shared_types INTERFACE)"));
  const auto types = analysis::cmake_targets_of(*s, cm, {"shared.types"});
  CHECK(std::find(types.begin(), types.end(), "shared_types") == types.end());
  CHECK(analysis::cmake_targets_of(*s, cm, {"nothing"}).empty());  // unknown
  CHECK(analysis::cmake_targets_of(*s, cm, {}).empty());
  const auto app = analysis::cmake_targets_of(*s, cm, {"app"});
  CHECK(std::find(app.begin(), app.end(), "app") != app.end());
  // A name of one letter is a name.
  test::TempDir one;
  test::write(one / "project.ksl", "@project small\nidea    x\nlang    cpp\n");
  test::write(one / "blocks/a/block.ksl", "@block a\npurpose the only block\nkind    leaf\nest     S\n");
  auto small = project::load_schema(one.path());
  REQUIRE(small);
  CHECK(analysis::cmake_targets_of(*small, "add_library(a STATIC ${_a})\nadd_library( b STATIC)\n", {"a"}) == std::vector<std::string>{"a"});
}

TEST_CASE("cmake: what a failed build could not write belongs to a block of the schema (ADR 0085)") {
  test::FixtureCopy p("wavkit");
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  CHECK(analysis::block_of_output(*s, "CMakeFiles/dsp_gain.dir/blocks/dsp/gain/impl/gain.cpp.o") == "dsp.gain");
  CHECK(analysis::block_of_output(*s, "CMakeFiles/dsp_gain_tests.dir/blocks/dsp/gain/tests/unit/a.cpp.o") == "dsp.gain");
  CHECK(analysis::block_of_output(*s, "libstream_ring.a") == "stream.ring");
  CHECK(analysis::block_of_output(*s, "out/lib/libstream_ring.a") == "stream.ring");
  CHECK(analysis::block_of_output(*s, "out\\Debug\\stream_ring.lib") == "stream.ring");
  CHECK(analysis::block_of_output(*s, "shared_types_tests") == "shared.types");  // not the group "shared"
  CHECK(analysis::block_of_output(*s, "stream_integration") == "stream");
  CHECK(analysis::block_of_output(*s, "wavkit") == "app");  // the program has the project's name
  CHECK(analysis::block_of_output(*s, "wavkit.exe") == "app");
  CHECK(analysis::block_of_output(*s, "CMakeFiles/kk_doctest_main.dir/main.cpp.o").empty());
  CHECK(analysis::block_of_output(*s, "").empty());
}
