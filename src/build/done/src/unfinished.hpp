#pragma once
// What the project has and lacks, read from its cards and files.
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/build/done.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

// The project as one look at it finds it.
struct Standing {
  project::Schema schema;
  std::vector<analysis::CodeFile> files;
  std::vector<project::Issue> issues;
  std::set<std::string> written;  // blocks with code
  std::vector<project::Issue> imported_calls;  // what cards of imported blocks call and their code does not
};
// `known`: the index of a project that has most of these files, "" = none.
Result<Standing> standing(const std::filesystem::path& root, const std::filesystem::path& known = {});

std::vector<std::string> unwritten(const Standing& s);
// Every code file of the block was another block's before: it was cut out or moved, nobody wrote it.
bool moved_from(const Standing& before, const Standing& now, const std::string& block);
std::vector<std::string> without_tests(const Standing& s);
std::vector<Found::Test> idle_tests(const Standing& s);
// The blocks these files belong to, now or before.
std::vector<std::string> blocks_of(const std::vector<std::string>& files, const Standing& now, const Standing& before);
// Another text once a card or a code file is another.
std::string sources_print(const Standing& s);

}  // namespace kk::build
