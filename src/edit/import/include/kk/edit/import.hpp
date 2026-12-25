#pragma once
// karkas import (stage 11, docs/adr/0009): turns existing code into blocks without moving it, in
// every language of `lang` in project.ksl (docs/adr/0051). Deterministic, no model calls:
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
#include "kk/project/model.hpp"

namespace kk::edit {

struct ImportOptions {
  std::vector<std::string> exclude;  // extra folders to skip, project-relative
  std::size_t max_ports = 24;        // fn ports per block; the rest are named in a note
  // Clustering (docs/adr/0060): a folder with at least cluster_min_modules modules or cluster_min_lines lines
  // of code is cut into sub-groups of modules that use each other much (Leiden over includes, calls and
  // similar names). Everything is still one @change the human approves.
  bool cluster = true;
  std::size_t cluster_min_modules = 12;
  std::size_t cluster_min_lines = 3000;
};

struct ImportPlan {
  std::vector<project::Block> blocks;   // new cards, parents before children
  std::vector<project::DiffLine> diff;  // "+ @block ..." lines of all cards
  std::vector<std::string> files;    // code files that became part of blocks
  std::vector<std::string> skipped;  // folders skipped on purpose (tests, third_party, ...)
  std::vector<std::string> tests;    // test programs left out (foo_test.cc ...), docs/adr/0048
  std::vector<std::string> warnings;
  std::vector<std::string> clustered;  // "engine: 40 modules -> 5 groups (+ 3 alone)"
  int groups = 0;
  int leaves = 0;  // leaf + entry + shared
  int links = 0;   // call + use lines
};

Result<ImportPlan> plan_import(const std::filesystem::path& root, const ImportOptions& opts = {});

// Text of the plan for the terminal: tree of blocks with their files and links.
std::string describe_plan(const ImportPlan& plan);

}  // namespace kk::edit
