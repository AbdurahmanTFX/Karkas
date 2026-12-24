#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <string>

#include "kk/analysis/cmake.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;

namespace {

project::Schema schema_of(const std::filesystem::path& p) {
  auto s = project::load_schema(p);
  REQUIRE(s);
  return *s;
}

}  // namespace

TEST_CASE("build: the reference project builds with the generated CMake, tests pass, probes are recorded") {
  test::FixtureCopy p("wavkit");
  auto build_dir = p / "build";
  build::BuildOptions bo{p.path(), build_dir, KK_DOCTEST_INCLUDE_DIR, {}, 600s, {}};
  auto b = build::build(bo);
  REQUIRE(b);
  REQUIRE_MESSAGE(b->ok, b->summary << "\n" << b->log.substr(b->log.size() > 4000 ? b->log.size() - 4000 : 0));
  auto t = build::test({p.path(), build_dir, {}, {120s, {}}, p / ".karkas/probes", "build-test"});
  REQUIRE(t);
  CHECK_MESSAGE(t->ok, t->text);
  CHECK(base::contains(t->text, "tests stream.ring contract 3/3 unit 1/1"));
  CHECK(base::contains(t->text, "tests dsp integration 1/1"));
  // Only one subtree, by label (ctest -L stream).
  auto sub = build::test({p.path(), build_dir, {"stream"}, {120s, {}}, {}, {}});
  REQUIRE(sub);
  CHECK(sub->blocks.size() == 2);

  // Run the program end to end with probes on.
  std::string wav = (p / "in.wav").string();
  {
    std::string hdr = "RIFF";
    auto put = [&](std::uint32_t v, int n) {
      for (int i = 0; i < n; ++i) hdr.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
    };
    const std::uint32_t frames = 48000;
    put(36 + frames * 4, 4);
    hdr += "WAVEfmt ";
    put(16, 4);
    put(1, 2);
    put(2, 2);
    put(48000, 4);
    put(48000 * 4, 4);
    put(4, 2);
    put(16, 2);
    hdr += "data";
    put(frames * 4, 4);
    for (std::uint32_t i = 0; i < frames * 2; ++i) put(static_cast<std::uint16_t>((i % 200) * 100), 2);
    test::write(wav, hdr);
  }
  auto run = base::run({{(build_dir / "wavkit").string(), "--gain", "0.5", "--echo", "20", "-o",
                           (p / "out.wav").string(), wav},
                          p.path(),
                          60s,
                          {{"KARKAS_PROBE_DIR", (p / ".karkas/probes").string()}, {"KARKAS_PROBE_RUN", "app"}}});
  REQUIRE(run);
  CHECK_MESSAGE(run->ok(), run->output);
  CHECK(std::filesystem::file_size(p / "out.wav") == 44 + 48000 * 4);
  CHECK(std::filesystem::exists(p / ".karkas/probes/app.jsonl"));
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  CHECK(base::contains(analysis::Views(**idx).probes("stream"), "probe stream.pump->stream.ring fill"));

  // The composition root has unit tests too: its impl/ without main.cpp, linked with the leaves.
  test::write(p / "blocks/app/tests/unit/app_test.cpp",
              "#include <doctest/doctest.h>\n\nint run_app(int argc, char** argv);\n\n"
              "TEST_CASE(\"app: the composition root links without main.cpp\") { CHECK(&run_app != nullptr); }\n");
  // A standalone test with a main() of its own is a program of its own, not a second main() in
  // the doctest program (flappy-karkas: "multiple definition of main" stopped the whole build).
  test::write(p / "blocks/app/tests/unit/test_gate.cpp",
              "#include <cstdio>\nint run_app(int argc, char** argv);\n"
              "int main() { std::puts(\"gate ok\"); return &run_app != nullptr ? 0 : 1; }\n");
  REQUIRE(edit::write_cmake(schema_of(p.path())));
  // Test files removed after the CMakeLists.txt was written: the configure goes on without that
  // test program instead of failing for the whole project ("No SOURCES given to target").
  std::filesystem::remove(p / "blocks/mix/tests/contract/mix_contract.cpp");
  auto again = build::build(bo);
  REQUIRE(again);
  REQUIRE_MESSAGE(again->ok, again->summary);
  auto app_tests = build::test({p.path(), build_dir, {"app"}, {120s, {}}, {}, {}});
  REQUIRE(app_tests);
  CHECK_MESSAGE(base::contains(app_tests->text, "tests app unit 2/2"), app_tests->text);
  // A tests/ folder with only .gitkeep is no test program at all.
  auto cm = analysis::gen_cmake(schema_of(p.path()));
  CHECK_FALSE(base::contains(cm, "add_executable(mix_tests"));
  CHECK(base::contains(cm, "add_executable(app_tests ${_app_tests} ${_app_lib})"));
  CHECK(base::contains(cm, "list(REMOVE_ITEM _app_tests \"${CMAKE_CURRENT_SOURCE_DIR}/blocks/app/tests/unit/test_gate.cpp\")"));
  CHECK(base::contains(cm, "add_test(NAME app/unit:test_gate COMMAND app_test_gate)"));

  // A leaf without a link physically cannot include another leaf's api (5.5).
  auto mix = p / "blocks/mix/impl/mix.cpp";
  test::write(mix, "#include \"ring.hpp\"\n" + test::read(mix));
  auto bad = build::build(bo);
  REQUIRE(bad);
  CHECK_FALSE(bad->ok);
  CHECK(base::contains(bad->summary, "ring.hpp"));
  CHECK(base::contains(bad->summary, "blocks/mix/impl/mix.cpp"));
}
