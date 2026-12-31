#pragma once
// A piece cut out of the box of uncut code (docs/adr/0124): its files stay where they are, its card names them and what crosses its border.
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"

namespace kk::edit {

struct CutWish {
  std::vector<std::string> what;  // files, folders or functions
  std::string id, purpose;        // "": told by the code
};

// A function on one side of the border that the other side calls.
struct Crossing {
  std::string name, signature;    // "Ring::push", "push(int) -> bool"
  std::string file, block;        // where it is defined, and whose that is
  int line = 0;
  std::vector<std::string> from;  // the files that call it
  std::optional<project::Port> port;  // of a function, as a card writes it
};

// What both sides have in their hands without a call.
struct Shared {
  std::string kind, name;                    // variable | env | file | callback
  std::vector<std::string> inside, outside;  // the functions that touch it, "fill writes" when one changes it
  bool written_both = false;
  std::string owner;  // of a variable: the file it is defined in
};

struct Border {
  std::vector<Crossing> in, out;  // others call the piece; the piece calls others
  std::vector<Shared> shared;
  std::vector<std::string> unclear;  // files that bring the piece in without a call of it that could be told: "game.hpp (Ring)" names its types
};

struct Cut {
  project::Block card;
  Border border;
  std::vector<std::string> added;  // files taken along, each with its reason
  std::vector<std::string> tests;  // tests of the old code that name its functions: "tests/fuzzer.c: XXH32, XXH64"
  std::string diff;                // for propose_change
};

// Only files of an open box can be cut. Refused when both sides write the same variable after the files that own it were taken along
// three times: such a piece has no border that a test could hold.
Result<Cut> plan_cut(const std::filesystem::path& root, const CutWish& wish);
std::string to_text(const Cut& c);  // at most 4 KB, what it leaves out is counted

}  // namespace kk::edit
