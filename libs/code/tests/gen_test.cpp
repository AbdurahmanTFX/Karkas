#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/code/drift.hpp"
#include "kk/code/cmake.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/text.hpp"
#include "kk/index/index.hpp"
#include "kk/index/views.hpp"
#include "kk/runner/process.hpp"
#include "kk/runner/runner.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;

namespace {

core::Schema schema_of(const std::filesystem::path& p) {
  auto s = core::load_schema(p);
  REQUIRE(s);
  return *s;
}

}  // namespace

TEST_CASE("gen cmake: deterministic, one target per block, links from the schema (5.5)") {
  test::FixtureCopy p("wavkit");
  auto s = schema_of(p.path());
  auto a = code::gen_cmake(s);
  CHECK(a == code::gen_cmake(s));
  CHECK(a == test::read(p / "CMakeLists.txt"));  // the fixture holds the generated file
  auto h = code::cmake_hashes(a);
  CHECK(h.generated);
  CHECK(h.declared == h.actual);
  CHECK(core::contains(a, "add_library(stream_ring STATIC ${_src})"));
  CHECK(core::contains(a, "target_link_libraries(stream_ring PRIVATE shared_probe shared_types stream_pump)"));
  CHECK(core::contains(a, "add_library(shared_types INTERFACE)"));
  CHECK(core::contains(a, "add_library(dsp INTERFACE)"));
  CHECK(core::contains(a, "target_link_libraries(dsp INTERFACE dsp_chain dsp_echo dsp_gain dsp_lowpass)"));
  CHECK(core::contains(a, "add_test(NAME stream.ring/contract COMMAND stream_ring_tests \"-sf=*?tests?contract?*\")"));
  CHECK(core::contains(a, "set_tests_properties(stream.ring/contract PROPERTIES LABELS \"stream.ring;stream\")"));
  CHECK(core::contains(a, "add_executable(app ${_app})"));
  CHECK(core::contains(a, "OUTPUT_NAME wavkit"));
  CHECK(core::contains(a, "add_test(NAME dsp/integration COMMAND dsp_integration)"));
  CHECK(core::contains(a, "include(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/user.cmake\" OPTIONAL)"));
  auto w = code::write_cmake(s);
  REQUIRE(w);
  CHECK(w->written.empty());  // unchanged
}

TEST_CASE("gen cmake: a tests/ folder holding only .gitkeep gives no test program and no empty test") {
  test::FixtureCopy p("wavkit");
  // mix has tests/unit/.gitkeep and one contract test: a contract test, no unit test.
  auto a = code::gen_cmake(schema_of(p.path()));
  CHECK(core::contains(a, "add_test(NAME mix/contract COMMAND mix_tests"));
  CHECK_FALSE(core::contains(a, "add_test(NAME mix/unit"));
  std::filesystem::remove(p / "blocks/mix/tests/contract/mix_contract.cpp");
  auto b = code::gen_cmake(schema_of(p.path()));
  CHECK_FALSE(core::contains(b, "mix_tests"));
  // Every glob covers the extensions has_cpp counts.
  CHECK(core::contains(b, "/blocks/stream/ring/tests/*.cc\""));
  CHECK(core::contains(b, "/blocks/stream/ring/impl/*.cxx\""));
}

TEST_CASE("gen mocks: classes inheriting the neighbor interfaces with call records") {
  test::FixtureCopy p("wavkit");
  std::filesystem::remove(p / "blocks/stream/pump/mocks/io_reader_mock.hpp");
  auto r = code::write_mocks(schema_of(p.path()), "stream.pump");
  REQUIRE(r);
  REQUIRE(r->written.size() == 1);
  auto m = test::read(p / "blocks/stream/pump/mocks/io_reader_mock.hpp");
  CHECK(core::contains(m, "karkas:generated"));
  CHECK(core::contains(m, "#include \"reader.hpp\""));
  CHECK(core::contains(m, "class MockIReader : public ::wk::IReader {"));
  CHECK(core::contains(m, "std::function<Result<AudioFormat>(const std::string&)> on_open;"));
  CHECK(core::contains(m, "std::size_t frames(std::span<Frame> out) override {"));
  CHECK(m == test::read(test::fixture("wavkit") / "blocks/stream/pump/mocks/io_reader_mock.hpp"));
  // A hand-written mock (no marker) is kept.
  test::write(p / "blocks/stream/pump/mocks/io_reader_mock.hpp", "// mine\n");
  auto again = code::write_mocks(schema_of(p.path()), "stream.pump");
  REQUIRE(again);
  CHECK(again->skipped.size() == 1);
}

TEST_CASE("gen skel and probe for a new leaf") {
  test::FixtureCopy p("wavkit");
  test::write(p / "blocks/dsp/reverb/block.ksl",
              "@block dsp.reverb\npurpose apply Schroeder reverb to frames\nkind    leaf\nthread  main\n"
              "fn      process(Frame[]) -> void\nuse     shared.types\ninv     zero mix leaves samples unchanged\n");
  test::write(p / "blocks/dsp/reverb/api/reverb.hpp", "#pragma once\nstruct IReverb { virtual ~IReverb() = default; };\n");
  auto r = code::write_skel(schema_of(p.path()), "dsp.reverb");
  REQUIRE(r);
  CHECK(r->written.size() == 4);
  auto impl = test::read(p / "blocks/dsp/reverb/impl/reverb.cpp");
  CHECK(core::contains(impl, "karkas:skeleton"));
  CHECK(core::contains(impl, "#include \"reverb.hpp\""));
  CHECK(std::filesystem::exists(p / "blocks/dsp/reverb/tests/contract/.gitkeep"));
  auto pr = code::write_probe(schema_of(p.path()));
  REQUIRE(pr);
  CHECK(pr->written.empty());  // probe header already up to date in the fixture
}

TEST_CASE("gen: ci writes a GitHub workflow with the release checked by its hash, keeps an existing one (ADR 0070)") {
  test::FixtureCopy p{"wavkit"};
  auto r = code::write_ci(p.path(), "0.2.1", false);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto wf = test::read(p / ".github/workflows/karkas.yml");
  CHECK(core::contains(wf, "KARKAS_VERSION: \"0.2.1\""));
  CHECK(core::contains(wf, "sha256sum -c"));
  CHECK(core::contains(wf, "karkas check --base \"origin/${BASE}\" --format markdown --fail-on new"));
  CHECK(core::contains(wf, "${{ github.event.pull_request.number }}"));  // the workflow's own expressions survive
  CHECK(core::contains(*code::write_ci(p.path(), "0.3.0", false), "kept"));
  CHECK(core::contains(test::read(p / ".github/workflows/karkas.yml"), "0.2.1"));
  REQUIRE(code::write_ci(p.path(), "0.3.0", true));
  CHECK(core::contains(test::read(p / ".github/workflows/karkas.yml"), "0.3.0"));
  CHECK_FALSE(code::write_ci(p.path(), "dev", true));
}

TEST_CASE("build: the targets of some blocks in the generated CMake, none for a group or a block without one (ADR 0083)") {
  test::FixtureCopy p("wavkit");
  auto s = core::load_schema(p.path());
  REQUIRE(s);
  REQUIRE(code::write_cmake(*s));
  const auto cm = test::read(p / "CMakeLists.txt");
  CHECK(code::cmake_targets_of(*s, cm, {"mix"}) == std::vector<std::string>{"mix", "mix_tests"});
  CHECK(code::cmake_targets_of(*s, cm, {"dsp.chain", "mix"}) == std::vector<std::string>{"dsp_chain", "dsp_chain_tests", "mix", "mix_tests"});
  CHECK(code::cmake_targets_of(*s, cm, {"dsp"}).empty());      // a group: its tests are its children's
  // A header-only shared block is an INTERFACE library, no target a build can name: only its tests are built.
  CHECK(core::contains(cm, "add_library(shared_types INTERFACE)"));
  const auto types = code::cmake_targets_of(*s, cm, {"shared.types"});
  CHECK(std::find(types.begin(), types.end(), "shared_types") == types.end());
  CHECK(code::cmake_targets_of(*s, cm, {"nothing"}).empty());  // unknown
  CHECK(code::cmake_targets_of(*s, cm, {}).empty());
  const auto app = code::cmake_targets_of(*s, cm, {"app"});
  CHECK(std::find(app.begin(), app.end(), "app") != app.end());
}

TEST_CASE("build: what a failed build could not write belongs to a block of the schema (ADR 0085)") {
  test::FixtureCopy p("wavkit");
  auto s = core::load_schema(p.path());
  REQUIRE(s);
  CHECK(code::block_of_output(*s, "CMakeFiles/dsp_gain.dir/blocks/dsp/gain/impl/gain.cpp.o") == "dsp.gain");
  CHECK(code::block_of_output(*s, "CMakeFiles/dsp_gain_tests.dir/blocks/dsp/gain/tests/unit/a.cpp.o") == "dsp.gain");
  CHECK(code::block_of_output(*s, "libstream_ring.a") == "stream.ring");
  CHECK(code::block_of_output(*s, "shared_types_tests") == "shared.types");  // not the group "shared"
  CHECK(code::block_of_output(*s, "stream_integration") == "stream");
  CHECK(code::block_of_output(*s, "wavkit") == "app");  // the program has the project's name
  CHECK(code::block_of_output(*s, "wavkit.exe") == "app");
  CHECK(code::block_of_output(*s, "CMakeFiles/kk_doctest_main.dir/main.cpp.o").empty());
  CHECK(code::block_of_output(*s, "").empty());
}
