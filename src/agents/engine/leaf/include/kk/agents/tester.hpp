#pragma once
// The tester: contract tests of a block, integration tests of a group, behaviour tests of an imported project (12.1, ADR 0029).
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// The project's tests (files under [test] dir that no card lists) a failed test run names: no worker may
// change them, so a worker sent again for them only climbs the tiers (bugs.txt 26).
std::vector<std::string> tests_of_no_block(const project::Schema& s, const std::string& test_dir, const std::string& text);

// How the tests of an imported project are written: its test folder with what lies in it, its shortest test, its guide.
std::string project_tests_note(const Desk& desk);

// The behaviour test of a finished feature of an imported project (ADR 0029): a tester writes one test
// in the project's own framework ([test] dir, as [test] guide says) and runs it with the project's test
// command, which gets the ticket's test files in KK_TEST_FILES. `what`: the ticket and what was done.
LeafOutcome run_behavior_tester(Desk& desk, const std::string& block, const std::string& tid, const std::string& what);

// Tests of what a block guarantees, `what` says of which guarantees (docs/adr/0095): by a tester who does not see its code.
LeafOutcome run_guarantee_tester(Desk& desk, const std::string& block, const std::string& what);

LeafOutcome run_tester(Desk& desk, const std::string& block, const std::string& tid, bool integration = false,
                       const std::string& fix_task = "");

}  // namespace kk::agents
