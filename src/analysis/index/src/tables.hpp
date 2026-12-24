#pragma once
// The tables of the index and what fills them; each step runs in the transaction of Index::update.
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/db.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

// Everything an update found, as the tables get it.
struct Contents {
  const project::Schema& schema;
  const project::ProjectState& state;
  const std::vector<CodeFile>& files;
  const IndexFacts& facts;
  const std::vector<project::Issue>& issues;  // KSL checks and drift
  const std::vector<ResolvedRef>& refs;
  std::vector<project::LinkInfo> links;       // schema.links(), once for every table (ADR 0028)
};

namespace tables {

// Cards and code.
VoidResult clear(Db& db);
VoidResult write_blocks(Db& db, const Contents& c);
VoidResult write_links(Db& db, const Contents& c);
VoidResult write_code(Db& db, const Contents& c);
VoidResult write_issues(Db& db, const Contents& c);
VoidResult write_tests(Db& db, const Contents& c);
// The project's name and idea and the order its blocks are shown in, with `values` (the fingerprints).
VoidResult write_meta(Db& db, const Contents& c, std::vector<std::pair<std::string, std::string>> values);

// What every agent run writes, apart from the code: tickets and probes are read again, run journals not in the table
// are added.
VoidResult refresh_service(Index& index, const std::filesystem::path& root, const std::string& fingerprint);

}  // namespace tables

// "size:mtime" of a file and of the files of a folder: whether they changed without reading them.
std::string file_fingerprint(const std::filesystem::path& p);
std::string dir_fingerprint(const std::filesystem::path& dir);

}  // namespace kk::analysis
