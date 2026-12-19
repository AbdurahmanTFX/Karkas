#pragma once
// Stand-alone drift check (used by `karkas check`): analyzes every code file and
// returns D01–D12 issues.
#include <string_view>
#include <vector>

#include "kk/core/schema.hpp"
#include "kk/index/index.hpp"

namespace kk::code {

std::vector<core::Issue> check_drift(const core::Schema& schema);

// D12 alone: the keys the blocks (or the one named) read of data another block makes and that block does not give, in a project of
// a language without declared types (docs/adr/0091). Hints: code that tries several names for one value is named too.
std::vector<core::Issue> handed_key_issues(const core::Schema& schema, const std::vector<index::CodeFile>& files, std::string_view only = {});
// The build of D12 (part of CppAnalyzer::version(): the index keeps the issues until it changes).
std::string handed_version();

}  // namespace kk::code
