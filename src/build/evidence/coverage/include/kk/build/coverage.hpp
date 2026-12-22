#pragma once
// Which test runs what (docs/adr/0095): the block a test belongs to, the tests a change asks for, the parts failing tests
// point at. Read from the lines each test ran; no model is asked.
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/error.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

// A function a test ran.
struct Covered {
  std::string block, unit;
  int lines = 0;
  std::string hash;  // of its code then
  bool operator==(const Covered&) const = default;
};
struct TestFacts {
  std::string name;
  bool passed = true;
  std::vector<Covered> units;                               // by block, then by name
  std::vector<std::pair<std::string, std::string>> files;   // files of the tests it ran → the hash of each
};
struct TestMap {
  std::vector<TestFacts> tests;
  [[nodiscard]] const TestFacts* find(std::string_view name) const;
};

struct MeasureOptions {
  const TestMap* before = nullptr;  // what is still true of it is kept, the rest runs
  int jobs = 1;                     // tests at a time; more only where they do not disturb each other
  std::chrono::seconds budget{0};   // no test is started after it; 0 = no limit
  // After each test; `so_far` makes the map of what is known by then.
  std::function<void(std::size_t done, std::size_t of, const std::function<TestMap()>& so_far)> on_progress;
};
// `graph`: of the project as it lies in the copy.
Result<TestMap> measure_tests(IRig& rig, const analysis::UnitGraph& graph, const MeasureOptions& o);

// The smallest block or group that holds the blocks a test runs at least `lines` lines of; what every block may use (kind
// shared) counts only where nothing else is run. "" = the project as a whole, or nothing at all.
std::string home_of(const project::Schema& schema, const TestFacts& test, int lines);

// The tests that ran code which is another one now, and those that failed.
std::vector<std::string> outdated(const TestMap& map, const analysis::UnitGraph& now, const std::filesystem::path& root);

struct Suspect {
  std::string part;                // "lib.ring:take"
  double score = 0;                // Ochiai: 1 = every failing test runs it and no passing one does
  int failed = 0, passed = 0;      // tests that run it
  std::vector<std::string> units;  // its functions with the highest score
};
// Best first; nothing where no test fails.
std::vector<Suspect> suspects(const TestMap& map, const guarantees::Assembly& now);

Result<TestMap> load_tests(const std::filesystem::path& file);  // none when there is no file
Result<void> save_tests(const std::filesystem::path& file, const TestMap& map);
std::filesystem::path tests_file(const std::filesystem::path& root);

std::string to_text(const TestMap& map, const guarantees::Assembly& now, int home_lines);
std::string to_text(const std::vector<Suspect>& suspects, std::size_t most = 10);

}  // namespace kk::build
