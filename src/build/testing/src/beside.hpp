#pragma once
// Beside C++ that Karkas builds with CMake: the tests of the blocks in other languages, which ctest knows nothing of.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/base/process.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

struct BesideTests {
  std::vector<BlockTests> blocks;     // of those that have such tests, sorted
  std::string log;                    // what the tests that failed wrote, in a few lines
  std::vector<std::string> unknown;   // blocks whose tests nobody knows how to run, sorted
  std::vector<std::string> skipped;   // blocks whose tests all said that they are to be left out, sorted
  std::string cut;                    // as in TestRun
  [[nodiscard]] bool ok() const;
};

// `asked`: blocks and groups; none = all. [test] command of karkas.toml says how they run; without one the usual command of their language does.
Result<BesideTests> tests_beside(const project::Schema& schema, const project::Config& cfg, const std::vector<analysis::CodeFile>& files,
                                 const std::vector<std::string>& asked, const Patience& patience);

// All these blocks, and those inside them, are in other languages than C and C++ with all they have: CMake has nothing to build for them.
bool all_beside(const project::Schema& schema, const std::vector<analysis::CodeFile>& files, const std::vector<std::string>& blocks);

// Karkas' own script of the plain tests of Python says its sum at the end. Without one a test ended the program before, whatever its exit code.
bool ended_early(const base::RunResult& r);

// The command runs the tests of a language whose runner says its sum, and by that sum it left every test out.
bool all_skipped(const std::filesystem::path& root, const std::string& command, const base::RunResult& r);

// The results of `more` added to `into`: a block with tests in two languages has one answer.
void join_tests(std::vector<BlockTests>& into, const std::vector<BlockTests>& more);

}  // namespace kk::build
