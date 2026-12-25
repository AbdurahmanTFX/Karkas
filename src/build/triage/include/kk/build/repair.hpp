#pragma once
// What the program knows about a project around a ticket, without a model (docs/adr/0085): what was broken before
// the work, what the work broke, in which order the blocks of a plan are sent, whose errors a failed build shows,
// and whether a ticket asks for the build.
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

// The project before the first agent of a ticket.
struct Baseline {
  bool known = false;  // false: nothing to compare with
  bool build_ok = true;
  bool ok = true;
  std::set<std::string> broken;   // blocks that did not build
  std::set<std::string> failing;  // "<block>: <kind>: <test case>" that failed
  std::set<std::string> pages;    // what the pages of the project loaded in vain (D11, docs/adr/0086)
  // Why its check was ended before its end, "" when it was not (docs/adr/0100). What it did not say counts as whole: what fails later is
  // looked at, not excused.
  std::string cut;
};
Baseline baseline_of(const TestRun& run);

// The blocks `block` needs to build, transitively and without itself; a group needs the blocks inside it.
std::set<std::string> uses_of(const project::Schema& schema, const std::string& block);
// The blocks `block` is written after: those it uses and, outside C/C++, those that make the data it is handed
// (project::handed_data, docs/adr/0091), so that it reads the names they chose.
std::set<std::string> written_before(const project::Schema& schema, const std::string& block);

// What `now` breaks that was whole before; empty = no regression. A block that did not build before, or that uses one
// that did not, was never seen whole: its errors and failing tests are no regression.
struct Regression {
  std::string block;  // "" = the project as a whole
  std::string text;   // "<block> does not build any more", "<block>: <test case> fails"
};
std::vector<Regression> regressions(const project::Schema& schema, const Baseline& before, const TestRun& now);
// "ring: unit: turns fails"; the test of no block stands without one.
std::string failure_line(const std::string& block, const std::string& failure);

// The block itself builds and none of its tests fails in `run`, which was not ended before its end.
bool block_ok(const TestRun& run, const std::string& block);

// What an agent has left of the errors and failures `was` after its session: false = not one of them is gone (a moved
// line is the same error). A session that uncovers new errors behind old ones made progress.
bool made_progress(const std::vector<std::string>& was, const std::vector<std::string>& now);

// The same blocks, each after the blocks it uses; the given order stays where the links say nothing and inside a cycle.
std::vector<std::string> dependency_order(const project::Schema& schema, std::vector<std::string> blocks);

// The errors of a failed build under the block whose file they name, the blocks in dependency order, then the errors
// that name no file of a block (the linker's). At most `max_lines` lines, shared fairly between the blocks.
std::string errors_by_block(const project::Schema& schema, const TestRun& run, std::size_t max_lines = 80);

// The words of a ticket ask for the build: Only = for nothing else ("собери проект", "fix the errors until it builds"),
// Also = among other things, No = not at all.
enum class BuildAsk { No, Also, Only };
BuildAsk build_ask(std::string_view text);

// What the program repairs without a model (docs/adr/0088), and what it did, one line each: a page that names a file which lies
// elsewhere in the project, when one file only has that name; a forgotten include of the standard library for a name
// the compiler did not find. Not in api/ (a contract) nor in generated files.
std::vector<std::string> fix_simple(const project::Schema& schema, const TestRun& run);

// Outside C/C++: why the tests do not show that the blocks work together (docs/adr/0092): no test names the files of most blocks an
// entry block calls, or its page. "" when one does, or when the entry block puts together fewer than two.
std::string no_whole_test(const project::Schema& schema);

}  // namespace kk::build
