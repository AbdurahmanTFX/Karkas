#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/cmake.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/own_folders.hpp"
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

TEST_CASE("gen cmake: a file that says the same already is not written") {
  test::FixtureCopy p("wavkit");
  auto w = edit::write_cmake(schema_of(p.path()));
  REQUIRE(w);
  CHECK(w->written.empty());  // unchanged
}

TEST_CASE("gen mocks: classes inheriting the neighbor interfaces with call records") {
  test::FixtureCopy p("wavkit");
  std::filesystem::remove(p / "blocks/stream/pump/mocks/io_reader_mock.hpp");
  auto r = edit::write_mocks(schema_of(p.path()), "stream.pump");
  REQUIRE(r);
  REQUIRE(r->written.size() == 1);
  auto m = test::read(p / "blocks/stream/pump/mocks/io_reader_mock.hpp");
  CHECK(base::contains(m, "karkas:generated"));
  CHECK(base::contains(m, "#include \"reader.hpp\""));
  CHECK(base::contains(m, "class MockIReader : public ::wk::IReader {"));
  CHECK(base::contains(m, "std::function<Result<AudioFormat>(const std::string&)> on_open;"));
  CHECK(base::contains(m, "std::size_t frames(std::span<Frame> out) override {"));
  CHECK(m == test::read(test::fixture("wavkit") / "blocks/stream/pump/mocks/io_reader_mock.hpp"));
  // A hand-written mock (no marker) is kept.
  test::write(p / "blocks/stream/pump/mocks/io_reader_mock.hpp", "// mine\n");
  auto again = edit::write_mocks(schema_of(p.path()), "stream.pump");
  REQUIRE(again);
  CHECK(again->skipped.size() == 1);
}

TEST_CASE("gen mocks: a block in another language beside C++ has no use for them (T-0022)") {
  test::FixtureCopy p("wavkit");
  const auto add = [&](const char* file, const std::string& line) { test::write(p / file, test::read(p / file) + line); };
  test::write(p / "project.ksl", base::replace_all(test::read(p / "project.ksl"), "lang    cpp", "lang    cpp python"));
  add("blocks/stream/pump/block.ksl", "lang python\n");
  std::filesystem::remove(p / "blocks/stream/pump/mocks/io_reader_mock.hpp");
  const auto s = schema_of(p.path());
  REQUIRE(s.find("stream.pump") != nullptr);
  REQUIRE(s.find("stream.pump")->language == "python");
  const auto r = edit::write_mocks(s, "stream.pump");
  REQUIRE(r);
  CHECK(r->written.empty());
}

TEST_CASE("gen skel and probe for a new leaf") {
  test::FixtureCopy p("wavkit");
  test::write(p / "blocks/dsp/reverb/block.ksl",
              "@block dsp.reverb\npurpose apply Schroeder reverb to frames\nkind    leaf\nthread  main\n"
              "fn      process(Frame[]) -> void\nuse     shared.types\ninv     zero mix leaves samples unchanged\n");
  test::write(p / "blocks/dsp/reverb/api/reverb.hpp", "#pragma once\nstruct IReverb { virtual ~IReverb() = default; };\n");
  auto r = edit::write_skel(schema_of(p.path()), "dsp.reverb");
  REQUIRE(r);
  CHECK(r->written.size() == 4);
  auto impl = test::read(p / "blocks/dsp/reverb/impl/reverb.cpp");
  CHECK(base::contains(impl, "karkas:skeleton"));
  CHECK(base::contains(impl, "#include \"reverb.hpp\""));
  CHECK(std::filesystem::exists(p / "blocks/dsp/reverb/tests/contract/.gitkeep"));
  auto pr = edit::write_probe(schema_of(p.path()));
  REQUIRE(pr);
  CHECK(pr->written.empty());  // probe header already up to date in the fixture
}

TEST_CASE("gen: a block that is a header alone gets no source file to fill in (T-0025)") {
  test::FixtureCopy p("wavkit");
  test::write(p / "blocks/dsp/reverb/block.ksl",
              "@block dsp.reverb\npurpose apply Schroeder reverb to frames\nkind    leaf\nthread  main\n"
              "fn      process(Frame[]) -> void\nuse     shared.types\ninv     zero mix leaves samples unchanged\n");
  test::write(p / "blocks/dsp/reverb/api/reverb.hpp", "#pragma once\ntemplate <class F>\nvoid process(F& frames) { for (auto& f : frames) f = f; }\n");
  const auto r = edit::write_skel(schema_of(p.path()), "dsp.reverb");
  REQUIRE(r);
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/reverb/impl"));
  CHECK(std::filesystem::exists(p / "blocks/dsp/reverb/tests/contract/.gitkeep"));
}

TEST_CASE("gen: ci writes a GitHub workflow with the release checked by its hash, keeps an existing one (ADR 0070)") {
  test::FixtureCopy p{"wavkit"};
  auto r = edit::write_ci(p.path(), "0.2.1", false);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto wf = test::read(p / ".github/workflows/karkas.yml");
  CHECK(base::contains(wf, "KARKAS_VERSION: \"0.2.1\""));
  CHECK(base::contains(wf, "sha256sum -c"));
  CHECK(base::contains(wf, "karkas check --base \"origin/${BASE}\" --format markdown --fail-on new"));
  CHECK(base::contains(wf, "${{ github.event.pull_request.number }}"));  // the workflow's own expressions survive
  CHECK(base::contains(*edit::write_ci(p.path(), "0.3.0", false), "kept"));
  CHECK(base::contains(test::read(p / ".github/workflows/karkas.yml"), "0.2.1"));
  REQUIRE(edit::write_ci(p.path(), "0.3.0", true));
  CHECK(base::contains(test::read(p / ".github/workflows/karkas.yml"), "0.3.0"));
  CHECK_FALSE(edit::write_ci(p.path(), "dev", true));
}

TEST_CASE("gen: mocks and skeletons name the folders of a block as the project calls them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  std::filesystem::remove(p / "src/stream/pump/fakes/io_reader_mock.hpp");
  REQUIRE(edit::write_mocks(schema_of(p.path()), "stream.pump"));
  const auto mock = test::read(p / "src/stream/pump/fakes/io_reader_mock.hpp");
  CHECK_MESSAGE(base::contains(mock, "mocks of the io.reader include/"), mock);
  std::filesystem::remove_all(p / "src/dsp/gain/code");
  REQUIRE(edit::write_skel(schema_of(p.path()), "dsp.gain"));
  const auto skeleton = test::read(p / "src/dsp/gain/code/gain.cpp");
  CHECK_MESSAGE(base::contains(skeleton, "the implementation of the include/ contract"), skeleton);
  const auto usual = test::usual_folders(mock + skeleton);
  CHECK_MESSAGE(usual.empty(), usual);
}
