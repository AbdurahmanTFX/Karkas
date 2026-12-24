#pragma once
// The tests of a project that runs them with a command of its own (docs/adr/0100): how those of some blocks run alone, and whose tests failed.
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

class OwnTests {
 public:
  // How a program is started: its words, and what it is called to a reader.
  struct Call {
    std::vector<std::string> argv;
    std::string shown;
  };
  OwnTests(const project::Schema& schema, const project::Config& cfg, const std::vector<analysis::CodeFile>& files, Patience patience);

  // Every test: [test] command, else ctest on the build folder.
  [[nodiscard]] const Call& all() const { return all_; }
  // The tests of `blocks` and no others, one call after another, with `also`, files of tests a ticket added. No call: these blocks have no
  // test. Nothing: Karkas does not know whose the tests are, or no way to run fewer than all.
  std::optional<std::vector<Call>> alone(const std::vector<std::string>& blocks, const std::vector<std::string>& also);
  // The tests that failed, by block, from what ctest prints at its end; "" is the block of a test without a label that names one.
  std::vector<BlockTests> failed(const std::string& output);

 private:
  [[nodiscard]] Call with(const std::vector<std::string>& more) const;  // the call of ctest with more words
  const std::map<std::string, std::vector<std::string>>& labelled();
  [[nodiscard]] std::vector<std::string> tests_of(const project::Block& b, bool by_name) const;
  [[nodiscard]] std::string folder_of(const project::Block& b) const;
  std::vector<Call> by_block_command(const std::vector<std::string>& blocks) const;
  std::optional<std::vector<Call>> by_labels(const std::vector<std::string>& blocks);
  std::optional<std::vector<Call>> by_files(const std::vector<std::string>& blocks, const std::vector<std::string>& also) const;

  const project::Schema& schema_;
  const project::Config& cfg_;
  const std::vector<analysis::CodeFile>& files_;
  Patience patience_;
  Call all_;
  bool ctest_;
  // A test of ctest -> the blocks its labels name; asked once, when somebody needs it.
  std::optional<std::map<std::string, std::vector<std::string>>> labelled_;
};

}  // namespace kk::build
