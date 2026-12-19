#pragma once
// Build and test without a model (karkas test, worker/tester tools, regression 12.4):
// regenerate CMake, configure, build, ctest by labels, record results for the index.
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/core/schema.hpp"
#include "kk/index/analyzer.hpp"
#include "kk/runner/process.hpp"
#include "kk/runner/runner.hpp"

namespace kk::agents {

struct TestRun {
  bool build_ok = false;
  bool ok = false;
  std::string build_summary;  // compressed errors
  std::vector<runner::BlockTests> blocks;
  std::string text;            // compact summary for models
  std::string build_warnings;  // compressed compiler warnings of the files this build compiled
  // A failed build (docs/adr/0085): every error line, and the blocks with something that could not be built, sorted.
  // Empty `broken` with a failed build: it failed as a whole (CMake did not configure, a project with its own build).
  std::vector<std::string> errors;
  std::vector<std::string> broken;
};

class ITestService {
 public:
  virtual ~ITestService() = default;
  // Builds everything (configure + build); `blocks` are ctest labels, empty = all tests.
  virtual kk::Result<TestRun> build_and_test(const std::vector<std::string>& blocks, bool build_only = false) = 0;
  // The whole project as it is (docs/adr/0085): the build goes on after errors, so every broken block is known, and the
  // tests of what was built run. The default is the build and all tests.
  virtual kk::Result<TestRun> check_project() { return build_and_test({}); }
  // Compiles the given files (relative to the project root) without linking: seconds instead of the
  // project's full build (ADR 0028). The default builds the project.
  virtual kk::Result<TestRun> compile_check(const std::vector<std::string>& files) {
    (void)files;
    return build_and_test({}, true);
  }
};

// Output of a project's own test command for a model: failure lines and counts, colours removed. A passed test of node
// --test is not listed, whatever words its name has.
std::string compress_test_output(const std::string& output);
// Outside C/C++ one command runs the tests of all blocks: whose tests failed, read from its output by the test files it names
// ("test at <file>:1:1" of node --test, "FAILED <file>::<name>" of pytest, a file in the lines of a failure). Empty when it names none.
std::vector<runner::BlockTests> failed_tests_by_block(const std::string& output, const std::vector<index::CodeFile>& files);

class TestService final : public ITestService {
 public:
  TestService(std::filesystem::path root, const core::Config& cfg);
  kk::Result<TestRun> build_and_test(const std::vector<std::string>& blocks, bool build_only = false) override;
  kk::Result<TestRun> check_project() override;
  // A project with its own build and a compile_commands.json: each file's compile command with
  // -fsyntax-only (no object, no link); otherwise the build.
  kk::Result<TestRun> compile_check(const std::vector<std::string>& files) override;
  // The build of "build and run" (ADR 0037): the program the human runs, so the project's own
  // build_command (not the quicker verify_command), else Karkas's configure + build (CMakeLists.txt
  // generated first when it is Karkas's). Its output goes to `on_output` as it comes; `on_wait` is
  // called when another build of the project holds the build lock. Not recorded as test results.
  kk::Result<runner::BuildResult> build_program(const runner::OutputSink& on_output, const std::function<void()>& on_wait = {});
  void set_probes(bool enabled) { probes_ = enabled; }
  // The folder that holds doctest/doctest.h for target builds (-DKARKAS_DOCTEST_DIR), docs/adr/0047: the
  // build tree's doctest of a developer build when it is still there, else the copy embedded in Karkas,
  // written once under data_home()/karkas (or <project_root>/.karkas/cache when data_home() is not
  // writable, BUG-02). "" when none works: the generated CMake finds doctest itself.
  static std::string doctest_include(const std::filesystem::path& project_root = {});
  // The same with its inputs given: `built_with` = the build tree's folder ("" = none), `data_dir` = where
  // the embedded copy goes (<data_dir>/doctest-<version>/doctest/doctest.h), `fallback_dir` = project-local
  // cache (<fallback_dir>/doctest/doctest.h) used when `data_dir` cannot be written.
  static std::string doctest_include(const std::string& built_with, const std::filesystem::path& data_dir,
                                     const std::filesystem::path& fallback_dir = {});

 private:
  // `whole`: the tests of what was built run although the build failed, and a first build has time to end.
  kk::Result<TestRun> check(const std::vector<std::string>& blocks, bool build_only, bool whole);
  // A project in lang auto settles on the languages of its code before it is built (ADR 0079); the commands
  // that this wrote to karkas.toml are used at once.
  void settle_lang();
  [[nodiscard]] const core::Config& cfg() const { return settled_ ? *settled_ : cfg_; }

  std::filesystem::path root_;
  const core::Config& cfg_;
  std::optional<core::Config> settled_;  // cfg_ with the commands settle_lang wrote
  bool probes_ = true;
};

// What to re-test after a change (12.4), computed from the schema.
struct RegressionPlan {
  std::vector<std::string> labels;        // ctest labels to run
  std::vector<std::string> needs_review;  // dependents whose contract changed
};
RegressionPlan regression_plan(const core::Schema& schema, const std::vector<std::string>& dependents,
                               const std::string& block, bool api_changed);

// The tests of the project as they are run for real, for who needs no more than the interface.
std::unique_ptr<ITestService> test_service(std::filesystem::path root, const core::Config& cfg);

}  // namespace kk::agents
