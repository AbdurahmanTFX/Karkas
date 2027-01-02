#pragma once
// karkas import: existing code comes under Karkas without moving a file, no model is called.
// All of it is one card, an open box, and each library of others a closed one (docs/adr/0124). With `whole` it is cut into
// blocks (stage 11, docs/adr/0009), in every language of `lang` in project.ksl (docs/adr/0051):
//   folders                  → groups (a leading src/ is dropped, one-child chains fold)
//   x.cpp + x.hpp (any area) → one leaf whose card lists the files ("files"); x.py, x.ts, x.sh → one
//   leaf per file; a Go package (folder) → one leaf; index.ts, mod.rs, __init__.py → named by the folder
//   public functions/methods of the headers (other languages: their public names, shell subcommands)
//                            → fn ports (names as KSL identifiers)
//   calls of those functions → call links; includes / imports without calls → use links
//   main()                   → the entry block; header-only modules without calls → shared
//   first comment of the header → purpose (otherwise a placeholder to describe later)
//   test folders and test programs (foo_test.cc next to foo.cc) stay out: the project's own suite
// The result is a list of new cards; the CLI turns it into a @change for approval.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/box.hpp"
#include "kk/project/model.hpp"

namespace kk::edit {

struct ImportOptions {
  bool whole = false;                // a map of all code instead of one box
  std::vector<std::string> exclude;  // project-relative folders: closed boxes; with `whole` they are skipped
  std::size_t max_ports = 24;        // fn ports per block; the rest are named in a note
  // Clustering (docs/adr/0060): a folder with at least cluster_min_modules modules or cluster_min_lines lines
  // of code is cut into sub-groups of modules that use each other much (Leiden over includes, calls and
  // similar names). Everything is still one @change the human approves.
  bool cluster = true;
  std::size_t cluster_min_modules = 12;
  std::size_t cluster_min_lines = 3000;
};

// A folder of others' code, and why it is taken for one.
struct Foreign {
  std::string path, why;
};

struct ImportPlan {
  std::vector<project::Block> blocks;   // new cards, parents before children
  std::vector<project::DiffLine> diff;  // "+ @block ..." lines of all cards
  std::vector<std::string> files;    // code files that became part of blocks
  std::vector<std::string> skipped;  // folders skipped on purpose (tests, third_party, ...)
  std::vector<std::string> tests;    // test programs left out (foo_test.cc ...), docs/adr/0048
  std::vector<std::string> warnings;
  std::vector<std::string> clustered;  // "engine: 40 modules -> 5 groups (+ 3 alone)"
  std::vector<Foreign> foreign;        // the folders that became closed boxes
  std::vector<project::LeftOut> left_out;  // code the boxes pass over
  int groups = 0;
  int leaves = 0;  // leaf + entry + shared
  int links = 0;   // call + use lines
};

// The libraries of others among the folders of a project: third_party/ and the like, and folders with a licence of their own and a build of
// their own or a place in lib/ or libs/. Only the outermost, sorted.
std::vector<Foreign> foreign_folders(const std::filesystem::path& root);

Result<ImportPlan> plan_import(const std::filesystem::path& root, const ImportOptions& opts = {});

// Text of the plan for the terminal: tree of blocks with their files and links.
std::string describe_plan(const ImportPlan& plan);

}  // namespace kk::edit
