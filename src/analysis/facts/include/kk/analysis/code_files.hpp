#pragma once
// The code files of a project with their blocks and roles, and the hashes that say what changed (6.2).
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

// Card text for L2 views: canonical, without comments.
// `formula`: with the lines area, part, give, need and proof, which the views and the prompts leave out (docs/adr/0095).
std::string card_text_without_comments(project::Block b, bool formula = false);

// Code files of all blocks: api/impl/tests/mocks of leaf-like blocks and
// tests/integration/<group id>/ for groups, with xxh3 content hashes.
std::vector<CodeFile> collect_code_files(const project::Schema& schema);

// Hash of all code files of a block (freshness of test results).
std::string block_code_hash(const std::vector<CodeFile>& files, std::string_view block);

// Hash of what the test results of a block depend on: its own code files and the api/ of
// every block linked to it. A neighbor's contract change makes earlier results stale.
std::string block_test_hash(const project::Schema& schema, const std::vector<CodeFile>& files, std::string_view block);

// The same over the links computed once by the caller (a loop over every block; ADR 0028).
std::string block_test_hash(const std::vector<project::LinkInfo>& links, const std::vector<CodeFile>& files, std::string_view block);

// Hash of the block's api/ files ("" when it has none); compared with the frozen hash (D05).
std::string block_api_hash(const std::vector<CodeFile>& files, std::string_view block);

// The code of this block is written, in a language without headers: its files are its interface. Beside C++ too nobody writes, freezes or
// asks for an api/ of it (docs/adr/0086, 0103).
bool without_headers(const std::vector<CodeFile>& files, std::string_view block);

// The code of this C or C++ block is written in its headers alone (a template): each function of its card has its body there, and nothing
// is declared that a source file would still have to define. In doubt false. It reads the headers of the block (T-0025).
bool whole_in_headers(const project::Schema& schema, const std::vector<CodeFile>& files, std::string_view block);

// What a declaration in a header leaves to do: Body = a source file defines it, Child = `= 0`, whoever fulfils the interface does,
// Nothing = `= default` and `= delete`. `lines` is the text of its file.
enum class Open { Nothing, Child, Body };
Open open_part(const std::vector<std::string>& lines, const DefFact& d);

// Hash of the top-level structure (ids, kinds, purposes, lifted links) for "approve L0".
std::string l0_hash(const project::Schema& schema);

}  // namespace kk::analysis
