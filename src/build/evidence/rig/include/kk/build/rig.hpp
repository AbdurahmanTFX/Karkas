#pragma once
// The tests of a project one at a time (docs/adr/0095): which there are, does one pass, which lines does it run. All of it in a
// copy under .karkas/cache/evidence, where a test of a change may break what it likes: the files of the user and their build
// folder are left alone.
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/config.hpp"

namespace kk::build {

// A file from the root of the project → its lines that ran, sorted.
using RanLines = std::map<std::string, std::vector<int>>;

struct TestRan {
  bool passed = false;
  bool timed_out = false;
  std::string output;  // the end of it
  RanLines lines;      // when they were asked for; a test that crashes leaves none
};

class IRig {
 public:
  virtual ~IRig() = default;
  [[nodiscard]] virtual std::filesystem::path tree() const = 0;  // the copy
  // Makes the copy what the project is now: also undoes what was changed in it.
  virtual Result<void> sync() = 0;
  // `tests`: only what these need; none = everything.
  virtual Result<BuildResult> build(const std::vector<std::string>& tests = {}) = 0;
  // false: the code runs as it is, a change of it costs nothing before the tests.
  [[nodiscard]] virtual bool compiles() const { return true; }
  // The tests of the last build, in the order of the project.
  virtual Result<std::vector<std::string>> tests() = 0;
  // The files of the project its command or its name says, a script; none for a program of the build.
  [[nodiscard]] virtual std::vector<std::string> files_of(const std::string& test) {
    (void)test;
    return {};
  }
  // One that was there before the last build is run without asking which there are now. `limit`: it is stopped then, with all it
  // started; 0 = as the options of the rig say.
  virtual Result<TestRan> run(const std::string& test, bool lines = false, std::chrono::seconds limit = {}) = 0;
};

struct RigOptions {
  std::string name = "tests";  // of the copy; who opens one of the same name waits until the other is closed
  std::chrono::seconds build_timeout{3600}, test_timeout{120};
};
// A project with CMake is built in a folder of its own and says its tests by ctest. Another one says in [evidence] of
// karkas.toml how it is built, how its tests are listed and how one of them runs.
Result<std::unique_ptr<IRig>> make_rig(const std::filesystem::path& root, const project::Config& cfg, const RigOptions& o = {});

// The lines of its output that say why, paths from the root of the project.
std::string why_failed(const TestRan& ran, const std::filesystem::path& tree);

// What a report of gcov (-t) or of lcov says ran, in the files of `tree`.
RanLines read_gcov(std::string_view report, const std::filesystem::path& tree);
RanLines read_lcov(std::string_view report, const std::filesystem::path& tree);

}  // namespace kk::build
