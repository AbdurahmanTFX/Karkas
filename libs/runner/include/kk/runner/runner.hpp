#pragma once
// Subprocesses of the target project (9.5, 8): cmake, ninja, ctest — with timeouts and a
// cleaned environment (API keys and other secrets are never passed on).
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <string_view>
#include <string>
#include <vector>

#include "kk/core/error.hpp"

namespace kk::runner {

namespace fs = std::filesystem;

// Called with each piece of a child's output as it comes (stdout + stderr merged), from the
// calling thread.
using OutputSink = std::function<void(std::string_view)>;

struct RunOptions {
  std::vector<std::string> argv;
  fs::path cwd;
  std::chrono::milliseconds timeout{300'000};
  std::map<std::string, std::string> env;  // added on top of the cleaned environment
  bool clean_env = true;
  // With clean_env = false: variables removed from the inherited environment (e.g. an API key
  // that would take precedence over a subscription login).
  std::vector<std::string> unset_env;
  std::size_t max_output = 8u << 20;  // bytes kept (stdout + stderr merged)
  // The output as it comes; it is kept in RunResult as well. "Build and run" streams its build
  // (ADR 0037).
  OutputSink on_output;
};

struct RunResult {
  int exit_code = -1;
  bool timed_out = false;
  std::string output;
  std::chrono::milliseconds duration{0};
  [[nodiscard]] bool ok() const { return !timed_out && exit_code == 0; }
};

kk::Result<RunResult> run(const RunOptions& opts);

// Environment for child processes: a whitelist of the parent's variables, without
// anything that looks like a secret, plus `extra`.
std::map<std::string, std::string> clean_environment(const std::map<std::string, std::string>& extra = {});
bool is_secret_name(std::string_view name);

// Only error lines, deduplicated, paths relative to `root`, at most `max_lines` (stage 5).
std::string compress_build_log(std::string_view log, const fs::path& root, std::size_t max_lines = 40);
// The same error lines one by one, the first `max` of them (docs/adr/0085: sorted by the block they name).
std::vector<std::string> build_errors(std::string_view log, const fs::path& root, std::size_t max = 400);
// What ninja could not write: the outputs of its "FAILED: ..." lines, in the log's order.
std::vector<std::string> failed_outputs(std::string_view log);
// Only compiler warning lines ("file:line:col: warning: ..."), deduplicated, paths relative to `root`.
std::string compress_build_warnings(std::string_view log, const fs::path& root, std::size_t max_lines = 40);

// --- build and test -------------------------------------------------------------------------
struct BuildOptions {
  fs::path source;                 // target project root
  fs::path build_dir;              // default <source>/build
  std::string doctest_include;     // passed as -DKARKAS_DOCTEST_DIR
  std::vector<std::string> targets;  // none = all (ADR 0083: the targets of the blocks a check is about)
  std::chrono::seconds timeout{300};
  std::vector<std::string> cmake_args;
  OutputSink on_output;            // the output of configure and build as it comes
  bool keep_going = false;         // build what can be built after an error: every block's errors in one build (ADR 0085)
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
};

kk::Result<BuildResult> build(const BuildOptions& opts);
// A command line run by the system's shell: {"sh", "-c", command}; Windows: cmd.exe /d /s /c (docs/adr/0046).
std::vector<std::string> shell_argv(const std::string& command);
// `command` as cmd.exe has to read it: the programs it names get backslashes ("build/app --x=a/b && ./run" ->
// "build\app --x=a/b && .\run"), because cmd.exe takes "/app" for a switch of a program "build" (docs/adr/0084).
// shell_argv does it on Windows; karkas.toml keeps one spelling for every system.
std::string cmd_exe_command(std::string command);

// A project's own build command (`[project] build_command`, ADR 0027), run by `sh -c` from `cwd`:
// nothing is configured by Karkas.
kk::Result<BuildResult> build_command(const std::string& command, const fs::path& cwd, std::chrono::seconds timeout,
                                      const OutputSink& on_output = {});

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
  std::chrono::seconds timeout{120};
  fs::path probe_dir;               // KARKAS_PROBE_DIR for the tests
  std::string probe_run;            // KARKAS_PROBE_RUN
};

struct TestSummary {
  bool ok = false;
  std::vector<BlockTests> blocks;
  std::string text;  // compact summary for models and humans
  std::string log;
};

kk::Result<TestSummary> test(const TestOptions& opts);
// Parses `ctest -V` output (exposed for tests).
std::vector<BlockTests> parse_ctest_output(std::string_view out, const fs::path& root);
std::string summarize(const std::vector<BlockTests>& blocks);

}  // namespace kk::runner
