#pragma once
// Stand-alone drift check: analyzes every code file and returns the issues of an analyzer, D01–D12 of the one of this block.
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

std::vector<project::Issue> check_drift(const project::Schema& schema, ICodeAnalyzer* analyzer = nullptr);

// D12 alone: the keys the blocks (or the one named) read of data another block makes and that block does not give, in a project of
// a language without declared types (docs/adr/0091). Hints: code that tries several names for one value is named too.
std::vector<project::Issue> handed_key_issues(const project::Schema& schema, const std::vector<CodeFile>& files, std::string_view only = {});
}  // namespace kk::analysis
