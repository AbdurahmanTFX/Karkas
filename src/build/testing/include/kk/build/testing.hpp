#pragma once
// Build and test without a model (karkas test, worker/tester tools, regression 12.4):
// regenerate CMake, configure, build, ctest by labels, record results for the index.
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/base/error.hpp"
#include "kk/base/process.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

struct TestRun {
  bool build_ok = false;
  bool ok = false;
  std::string build_summary;  // compressed errors
  std::vector<BlockTests> blocks;
  std::string text;            // compact summary for models
  std::string build_warnings;  // compressed compiler warnings of the files this build compiled
  // A failed build (docs/adr/0085): every error line, and the blocks with something that could not be built, sorted.
  // Empty `broken` with a failed build: it failed as a whole (CMake did not configure, a build command of the project's own). With the
  // project's own CMakeLists.txt it has the blocks the errors name and those asked for whose files do not compile (bugs.txt 34).
  std::vector<std::string> errors;
  std::vector<std::string> broken;
  // Why the build or the tests were ended before their end ("it wrote nothing for 600 s", "it was stopped"), "" when they were not
  // (docs/adr/0100). Such a run has neither passed nor failed: nobody knows what it would have said.
  std::string cut;
  // The C and C++ test files of the blocks that no target compiles, from the project root, sorted: they pass because nobody runs them
  // (docs/adr/0123). Empty when it is not known what the build and the test command compile.
  std::vector<std::string> tests_left_out;
  bool untested = false;  // `ok`, but no test ran: only the build has looked at the code
  // The blocks with tests of which none ran, and why: "all its tests are skipped" (docs/adr/0132). `ok` says nothing of them.
  std::map<std::string, std::string> not_tested;
  bool alone = false;  // no other tests than those of the blocks asked for ran (docs/adr/0100)
};

class ITestService {
 public:
  virtual ~ITestService() = default;
  // Builds, then runs the tests of `blocks` alone where the project can run them so (docs/adr/0100), else all of them; empty = all.
  virtual Result<TestRun> build_and_test(const std::vector<std::string>& blocks, bool build_only = false) = 0;
  // Every test, with an answer about `blocks`: the last check of work on them, and the way to a test that no block has as its own.
  virtual Result<TestRun> all_tests(const std::vector<std::string>& blocks) { return build_and_test(blocks); }
  // The whole project as it is (docs/adr/0085): the build goes on after errors, so every broken block is known, and the
  // tests of what was built run. The default is the build and all tests.
  virtual Result<TestRun> check_project() { return build_and_test({}); }
  // Compiles the given files (relative to the project root) without linking: seconds instead of the
  // project's full build (ADR 0028). The default builds the project.
  virtual Result<TestRun> compile_check(const std::vector<std::string>& files) {
    (void)files;
    return build_and_test({}, true);
  }
};

// Output of a project's own test command for a model: failure lines and counts, colours removed. A passed test of node
// --test is not listed, whatever words its name has.
std::string compress_test_output(const std::string& output);
// Outside C/C++ one command runs the tests of all blocks: whose tests failed, read from its output by the test files it names
// ("test at <file>:1:1" of node --test, "FAILED <file>::<name>" of pytest, a file in the lines of a failure). Empty when it names none.
std::vector<BlockTests> failed_tests_by_block(const std::string& output, const std::vector<analysis::CodeFile>& files);

class TestService final : public ITestService {
 public:
  TestService(std::filesystem::path root, const project::Config& cfg);
  Result<TestRun> build_and_test(const std::vector<std::string>& blocks, bool build_only = false) override;
  Result<TestRun> all_tests(const std::vector<std::string>& blocks) override;
  Result<TestRun> check_project() override;
  // A project with its own build and a compile_commands.json: each file's compile command with
  // -fsyntax-only (no object, no link); otherwise the build.
  Result<TestRun> compile_check(const std::vector<std::string>& files) override;
  // The build of "build and run" (ADR 0037): the program the human runs, so the project's own
  // build_command (not the quicker verify_command), else Karkas's configure + build (CMakeLists.txt
  // generated first when it is Karkas's). Its output goes to `on_output` as it comes; `on_wait` is
  // called when another build of the project holds the build lock. Not recorded as test results.
  Result<BuildResult> build_program(const base::OutputSink& on_output, const std::function<void()>& on_wait = {});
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
  // What runs after the build (docs/adr/0100): nothing; the tests of the blocks asked for, alone where that can be done; every test, with an
  // answer about these blocks; every test of what was built, although the build failed.
  enum class Span { Build, Blocks, All, Project };
  Result<TestRun> check(const std::vector<std::string>& blocks, Span span);
  // The tests of a project that runs them with a command of its own; `built` is what its build said, `asked` how the blocks were called: a
  // group stands for the blocks inside it.
  Result<TestRun> own_tests(TestRun built, const project::Schema& schema, const std::vector<analysis::CodeFile>& files,
                            const std::vector<std::string>& blocks, Span span, const std::string& asked);
  // A project in lang auto settles on the languages of its code before it is built (ADR 0079); the commands
  // that this wrote to karkas.toml are used at once.
  void settle_lang();
  [[nodiscard]] const project::Config& cfg() const { return settled_ ? *settled_ : cfg_; }
  // Builds and tests take as long as they need; what hangs is ended, and what the user stops (docs/adr/0100).
  [[nodiscard]] Patience patience() const;

  std::filesystem::path root_;
  const project::Config& cfg_;
  std::optional<project::Config> settled_;  // cfg_ with the commands settle_lang wrote
  bool probes_ = true;
};

// Whether a test file asks anything at all: a check, an assertion, an exit code of its own. What only stands in a comment or between
// quotes does not count; in doubt it does.
bool checks_something(std::string_view test_file);

// What to re-test after a change (12.4), computed from the schema.
struct RegressionPlan {
  std::vector<std::string> labels;        // ctest labels to run
  std::vector<std::string> needs_review;  // dependents whose contract changed
};
RegressionPlan regression_plan(const project::Schema& schema, const std::vector<std::string>& dependents,
                               const std::string& block, bool api_changed);

// The tests of the project as they are run for real, for who needs no more than the interface.
std::unique_ptr<ITestService> test_service(std::filesystem::path root, const project::Config& cfg);

}  // namespace kk::build
