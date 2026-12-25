#pragma once
// The smallest part of a change that makes a test fail (docs/adr/0095): pieces of the diff are left out, one half and one after
// the other, as long as it still fails (delta debugging, ddmin). Every try is built in the copy of the project; no model is asked.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"

namespace kk::build {

enum class Trial { Passes, Fails, Unknown };  // Unknown: it does not build

struct Shrunk {
  std::vector<std::size_t> smallest;  // it fails with these, and passes when one of them is left out
  std::string problem;                // why nothing can be said
  int runs = 0;
};
// Of 0 .. count-1. `test` gets sorted sets, none of them twice.
Result<Shrunk> shrink(std::size_t count, const std::function<Result<Trial>(const std::vector<std::size_t>&)>& test);

// Neighbouring lines that changed, or a file that came or went.
struct Piece {
  std::string file;             // from the root of the project
  std::string shown;            // "src/ring.cpp:12 -1 +2", "src/new.cpp: new"
  int from = 0, to = 0;         // its lines as they are now; where lines only went, the one before them
  int before = 1, removed = 0;  // the first line of the old text it takes away, or would stand before; how many it takes
  std::string text;             // what it puts there
};
struct Change {
  struct File {
    std::optional<std::string> before, after;  // none: there is no such file
    bool whole = false;                        // no text: it changes as a whole
  };
  std::map<std::string, File> files;
  std::vector<Piece> pieces;  // by file, then by line
};
// From a revision of git to the files as they are now, new ones that git does not know yet among them.
Result<Change> change_since(const std::filesystem::path& root, const std::string& rev);
// A file when only these pieces of the change are made; none: it is not there then.
std::optional<std::string> text_with(const Change& c, const std::string& file, const std::vector<std::size_t>& pieces);

struct FailingChange {
  std::string test, problem;           // why nothing was found
  std::vector<Piece> pieces;           // with these it fails, without one of them it does not
  std::vector<std::string> parts;      // where they stand: "lib.ring:take", a block, a file outside the blocks
  std::vector<std::string> contracts;  // what those parts rely on of each other
  std::size_t of = 0;                  // pieces of the whole change
  int runs = 0;                        // sets that were built
  std::string output;                  // why the test fails with these pieces
};
// The changes of tests are made in every try: what is looked for is the code that breaks the test as it is now. `on_try` hears
// how many sets were built and how many pieces are left.
Result<FailingChange> smallest_failing_change(IRig& rig, const guarantees::Assembly& now, const Change& change, const std::string& test,
                                              const std::function<void(int runs, std::size_t left)>& on_try = {});

// Which guarantee of one of these parts another one of them relies on; where no need says it, what it calls there.
std::vector<std::string> contracts_between(const guarantees::Assembly& a, const std::vector<std::string>& parts);

std::string to_text(const FailingChange& c);

}  // namespace kk::build
