#pragma once
// Is the work done (docs/adr/0123)? Karkas answers it, not the AI that did the work, and asks no model: what the cards say against the code,
// the build, the tests, whether the program starts and whether there is anything in its window. What was wrong before the task is told and
// holds nobody.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/border.hpp"
#include "kk/build/look.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

// What is still to do. kind: errors | build | tests | border | behaviour | stub | no-body | unwritten | untested | start | empty-window.
struct Missing {
  std::string kind;
  std::string block;  // "" = the project
  std::string text;   // what is wrong and what to do
  bool operator==(const Missing&) const = default;
};

struct Done {
  std::vector<Missing> missing;
  std::vector<std::string> notes;  // what holds nobody and a person may want to know
  std::string since;               // the snapshot it was measured from; "" = there is none, everything counts as new
  std::string fingerprint;         // of the project that was looked at (edit::fingerprint)
  std::string ask;                 // the AI stopped with this question to the user
  std::int64_t at = 0;             // unix time
  bool checked = false;            // it was looked at; false: only a question was noted
  [[nodiscard]] bool ok() const { return checked && missing.empty(); }
};

// Everything the verdict stands on. The rest is a sum.
struct Found {
  struct Test {
    std::string block, file;
  };
  std::vector<project::Issue> before, now;  // of the snapshot and of the project
  std::vector<std::string> changed;         // the blocks with a changed file or card, sorted
  std::vector<std::string> unwritten;       // designed, without code
  std::vector<std::string> no_tests;        // leaves with functions and without a test
  std::vector<Test> idle_tests;             // test files that check nothing
  std::vector<Test> left_out;               // test files no target compiles
  std::vector<std::string> known;           // blocks with an open bug ticket
  std::vector<BorderState> borders;         // of the pieces cut out of old code: those whose code changed, and those that have a test (docs/adr/0124)
  std::vector<std::string> mute_borders;    // pieces the task did not touch whose test told nothing before it either
  std::vector<std::string> in_box;          // changed files of code nobody has cut
  bool building = false;                    // the task wrote the first code of a block: what was designed is being built
  TestRun tests;
  Look look;
};
Done judge(const Found& f);

// Checks the project against the snapshot `since`; "" = the one the work of now began with (work_began).
Result<Done> check_done(const std::filesystem::path& root, const project::Config& cfg, const std::string& since = {});
// The snapshot of the first message since which work is open: what one message left undone is still the work at the next, until a check
// passed. With several chats at work the oldest of theirs, so that nothing of either is left out; when nothing is open the newest one.
std::string work_began(const std::filesystem::path& root);

// The last answer, .karkas/cache/done.json (no part of the work: git leaves the folder out).
VoidResult save_done(const std::filesystem::path& root, const Done& d);
std::optional<Done> last_done(const std::filesystem::path& root);
std::filesystem::path done_file(const std::filesystem::path& root);

// What the AI of the user is at, for whoever watches it.
struct Work {
  std::vector<edit::Snapshot> snapshots;  // the newest first
  std::string since;                      // the one the changes are counted from (work_began); "" = there is none
  std::vector<std::string> touched;       // the blocks with a changed file or card, sorted
  std::size_t files = 0, outside = 0;     // changed ones; of them those of no block
  std::optional<Done> done;               // the last answer
  bool done_is_old = false;               // the project is another one since
};
Work work_now(const std::filesystem::path& root, const project::Schema& schema);

std::string to_text(const Done& d);  // "DONE" or "NOT DONE: 3 things", a line each, the notes last; at most 3 KB
std::string to_json(const Done& d);

}  // namespace kk::build
