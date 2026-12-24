#pragma once
// The tests of a project with what they ran as somebody writes it down: nothing is built, nothing runs. Needs build.evidence.rig
// among the libraries of the test.
#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/rig.hpp"
#include "kk/build/runner.hpp"

namespace kk::test {

class ScriptedRig : public build::IRig {
 public:
  using Tests = std::vector<std::pair<std::string, build::TestRan>>;
  ScriptedRig(std::filesystem::path tree, Tests all) : tree_(std::move(tree)), all_(std::move(all)) {}
  [[nodiscard]] std::filesystem::path tree() const override { return tree_; }
  Result<void> sync() override { return {}; }
  Result<build::BuildResult> build(const std::vector<std::string>& = {}) override {
    ++builds;
    build::BuildResult b;
    b.ok = builds_well;
    b.summary = builds_well ? "" : "a.cpp:1: error: no";
    return b;
  }
  Result<std::vector<std::string>> tests() override {
    std::vector<std::string> names;
    for (const auto& [name, _] : all_) names.push_back(name);
    return names;
  }
  Result<build::TestRan> run(const std::string& test, bool, std::chrono::seconds) override {
    for (const auto& [name, r] : all_) {
      if (name != test) continue;
      asked.push_back(name);
      return r;
    }
    return fail("evidence", "no test");
  }
  [[nodiscard]] std::vector<std::string> files_of(const std::string& test) override { return scripts.contains(test) ? scripts.at(test) : std::vector<std::string>{}; }
  int builds = 0;
  bool builds_well = true;
  std::vector<std::string> asked;
  std::map<std::string, std::vector<std::string>> scripts;

 private:
  std::filesystem::path tree_;
  Tests all_;
};

}  // namespace kk::test
