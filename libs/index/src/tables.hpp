#pragma once
// The tables of the index and what fills them; each step runs in the transaction of Index::update.
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/core/schema.hpp"
#include "kk/index/analyzer.hpp"
#include "kk/index/db.hpp"
#include "kk/index/index.hpp"
#include "kk/index/state.hpp"

namespace kk::index {

// Everything an update found, as the tables get it.
struct Contents {
  const core::Schema& schema;
  const ProjectState& state;
  const std::vector<CodeFile>& files;
  const IndexFacts& facts;
  const std::vector<core::Issue>& issues;  // KSL checks and drift
  const std::vector<ResolvedRef>& refs;
  std::vector<core::LinkInfo> links;       // schema.links(), once for every table (ADR 0028)
};

namespace tables {

// Cards and code.
kk::VoidResult clear(Db& db);
kk::VoidResult write_blocks(Db& db, const Contents& c);
kk::VoidResult write_links(Db& db, const Contents& c);
kk::VoidResult write_code(Db& db, const Contents& c);
kk::VoidResult write_issues(Db& db, const Contents& c);
kk::VoidResult write_tests(Db& db, const Contents& c);
// The project's name and idea and the order its blocks are shown in, with `values` (the fingerprints).
kk::VoidResult write_meta(Db& db, const Contents& c, std::vector<std::pair<std::string, std::string>> values);

// What every agent run writes, apart from the code: tickets and probes are read again, run journals not in the table
// are added.
kk::VoidResult refresh_service(Index& index, const std::filesystem::path& root, const std::string& fingerprint);

}  // namespace tables

// "size:mtime" of a file and of the files of a folder: whether they changed without reading them.
std::string file_fingerprint(const std::filesystem::path& p);
std::string dir_fingerprint(const std::filesystem::path& dir);

}  // namespace kk::index
