#pragma once
// Which test runs what (docs/adr/0095): the block a test belongs to, the tests a change asks for, the parts failing tests
// point at. Read from the lines each test ran; no model is asked.
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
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
  std::string hash;  // of its code then, with the types and constants it is made with
  bool operator==(const Covered&) const = default;
};
// A file a test is made of; it belongs to no block.
struct TestFile {
  std::string path, hash;
  std::vector<int> lines = {};  // that ran, sorted; none: a script, all of it
  bool operator==(const TestFile&) const = default;
};
struct TestFacts {
  std::string name;
  bool passed = true;
  std::vector<Covered> units;    // by block, then by name
  std::vector<TestFile> files;
  std::vector<Covered> loaded = {};  // what of a file runs when it is loaded and is no function: constants, bodies of classes
  std::string asked = {};        // what a model saw when it said which guarantees this test checks, a hash; "": none was asked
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

// It ran the code there is now, and its own files are the ones there are now.
bool is_current(const TestFacts& test, const analysis::UnitGraph& now, const std::filesystem::path& root);
// The tests that ran code which is another one now, and those that failed.
std::vector<std::string> outdated(const TestMap& map, const analysis::UnitGraph& now, const std::filesystem::path& root);

// The code of a test: the functions and cases it runs in its files, as they are now.
struct TestCode {
  std::string path;
  int from = 0, to = 0;
  std::string text;  // "12 TEST_CASE(...) {\n13 ..."
};
std::vector<TestCode> code_of(const TestFacts& test, const std::filesystem::path& root);

// "put.G1 what is put comes out", test_put_G1_what_is_put: a test whose name begins with a guarantee, or has it as a word, is
// its proof when it passes and runs the functions that are its evidence.
struct NamedProof {
  std::string ref, test;  // "lib.ring:put.G1"
};
std::vector<NamedProof> proofs_by_name(const TestMap& map, const guarantees::Assembly& now);
// The proofs of the cards whose test is not among `tests`, all the tests there are: it was renamed or removed.
std::vector<NamedProof> lost_proofs(const std::vector<std::string>& tests, const guarantees::Assembly& now);
// Guarantees that are behind their code and whose tests noticed enough small wrong changes of it, when each of these tests passes
// on the code as it is now and runs their evidence. That nothing new came with the change they do not say.
std::vector<std::string> vouched_for(const TestMap& map, const guarantees::Assembly& now, const std::filesystem::path& root);

// A test that proves a guarantee runs another part too, and nothing leads there: not what the part of the guarantee calls or needs,
// not what the test names itself, not a program that runs whole. A callback, a registry, a global; or a need the formula lacks.
struct HiddenLink {
  std::string ref;                 // "lib.ring:put.G1"
  std::string part;                // "lib.log:sink", the block where it is not divided
  std::vector<std::string> tests;  // that show it
};
// Only tests that pass on the code as it is now, and parts they run at least `lines` lines of. What every test runs is left out: that
// is the start of the program.
std::vector<HiddenLink> hidden_links(const TestMap& map, const guarantees::Assembly& now, const std::filesystem::path& root, int lines);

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
std::string to_text(const std::vector<HiddenLink>& links);  // "" for none

}  // namespace kk::build
