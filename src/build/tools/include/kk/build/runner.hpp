#pragma once
// Building and testing the target project (9.5, 8): cmake, ninja and ctest, and what their output says in few lines.
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/process.hpp"

namespace kk::build {

namespace fs = std::filesystem;

// Only error lines, deduplicated, paths relative to `root`, at most `max_lines` (stage 5).
std::string compress_build_log(std::string_view log, const fs::path& root, std::size_t max_lines = 40);

// The same error lines one by one, the first `max` of them (docs/adr/0085: sorted by the block they name).
std::vector<std::string> build_errors(std::string_view log, const fs::path& root, std::size_t max = 400);

// What ninja could not write: the outputs of its "FAILED: ..." lines, in the log's order.
std::vector<std::string> failed_outputs(std::string_view log);

// Only compiler warning lines ("file:line:col: warning: ..."), deduplicated, paths relative to `root`.
std::string compress_build_warnings(std::string_view log, const fs::path& root, std::size_t max_lines = 40);

// --- build and test -------------------------------------------------------------------------

// How long a build or a run of tests may take (docs/adr/0100): as long as it needs. Two are ended: one that hangs, which writes nothing for
// `silence` (0: it may) or writes without an end, and one whose caller stops (asked a few times a second).
struct Patience {
  std::chrono::seconds silence{0};
  std::function<bool()> stop;
};
base::RunOptions patient(std::vector<std::string> argv, const fs::path& cwd, const Patience& patience);
// For `ctest --timeout`: without a word of ours it ends each test after 1500 s.
inline constexpr const char* kNoCtestTimeout = "10000000";

struct BuildOptions {
  fs::path source;                 // target project root
  fs::path build_dir;              // default <source>/build
  std::string doctest_include;     // passed as -DKARKAS_DOCTEST_DIR
  std::vector<std::string> targets;  // none = all (ADR 0083: the targets of the blocks a check is about)
  std::chrono::seconds timeout{0};  // of configure and build together, for who has to end by then; 0 = none
  std::vector<std::string> cmake_args;
  base::OutputSink on_output;            // the output of configure and build as it comes
  bool keep_going = false;         // build what can be built after an error: every block's errors in one build (ADR 0085)
  Patience patience;
};

struct BuildResult {
  bool ok = false;
  bool timed_out = false;
  std::string summary;   // compressed errors
  std::string warnings;  // compressed compiler warnings (of the files compiled in this build)
  std::string log;       // full output
  std::chrono::milliseconds duration{0};
  std::vector<std::string> errors;  // of a failed build: every error line (build_errors)
  std::vector<std::string> failed;  // and the outputs that were not written (failed_outputs)
  std::string cut;  // why it was ended before its own end: nobody knows whether it builds; "" when it was not (docs/adr/0100)
};
Result<BuildResult> build(const BuildOptions& opts);

// A project's own build command (`[project] build_command`, ADR 0027), run by `sh -c` from `cwd`:
// nothing is configured by Karkas.
Result<BuildResult> build_command(const std::string& command, const fs::path& cwd, const Patience& patience,
                                      const base::OutputSink& on_output = {});

struct Counts {
  int pass = 0;
  int total = 0;
};

struct BlockTests {
  std::string block;
  Counts contract, unit, integration;
  bool build_failed = false;
  std::vector<std::string> failures;  // "contract: <test case> (file:line)"
};

struct TestOptions {
  fs::path source;
  fs::path build_dir;
  std::vector<std::string> blocks;  // labels; empty = all tests
  Patience patience;                // a test that hangs fails, the others go on
  fs::path probe_dir;               // KARKAS_PROBE_DIR for the tests
  std::string probe_run;            // KARKAS_PROBE_RUN
};

struct TestSummary {
  bool ok = false;
  std::vector<BlockTests> blocks;
  std::string text;  // compact summary for models and humans
  std::string log;
  std::string cut;  // why it was ended before its own end, "" when it was not: the tests that had not run by then are not in `blocks`
};
Result<TestSummary> test(const TestOptions& opts);

// Parses `ctest -V` output (exposed for tests). `ended`: tests that were ended while they ran, by their numbers, and why they hang; "": they
// do not, nobody knows what they would have said.
std::vector<BlockTests> parse_ctest_output(std::string_view out, const fs::path& root, const std::map<int, std::string>& ended = {});
std::string summarize(const std::vector<BlockTests>& blocks);

}  // namespace kk::build
