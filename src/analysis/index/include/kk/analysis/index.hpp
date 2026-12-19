#pragma once
// SQLite index (7.1): derived from cards, code and .karkas state; rebuilt at any time.
// One writer (update()), many readers. Queries (7.3) return compact KSL text for
// models or structured rows (Snapshot) for the GUI.
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/db.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

// Bump when a table or the KSL checks change (ADR 0029: drift.col, meta service_fingerprint).
inline constexpr std::string_view kDbSchemaVersion = "4";

struct UpdateOptions {
  bool full = false;                  // ignore fingerprints and re-analyze every file
  ICodeAnalyzer* analyzer = nullptr;  // nullptr = no code facts, no D checks
};

struct UpdateStats {
  bool changed = false;
  bool full = false;
  int blocks = 0;
  int files = 0;
  int analyzed = 0;
  double ms = 0;
  bool service_only = false;  // only tickets, changes, probes or run journals changed (ADR 0029)
};

class Index {
 public:
  // Opens (and creates) <root>/.karkas/index.db.
  static Result<std::unique_ptr<Index>> open(const fs::path& project_root);
  // Opens an index at an explicit path (tests).
  static Result<std::unique_ptr<Index>> open_at(const fs::path& project_root, const fs::path& db_file);

  Result<UpdateStats> update(const UpdateOptions& opts = {});

  [[nodiscard]] const fs::path& root() const { return root_; }
  Db& db() { return db_; }
  [[nodiscard]] Snapshot snapshot();
  // Last schema loaded by update() (empty before the first update).
  [[nodiscard]] const project::Schema* schema() const { return schema_ ? schema_.get() : nullptr; }

  // Every issue of the last analysis — KSL checks and drift — in the order `karkas check` prints
  // them; with update() first, the answer of `karkas check` and kk_check (ADR 0029).
  std::vector<project::Issue> issues();
  std::vector<RunRow> runs(std::string_view since_ts = "");
  VoidResult insert_run(const RunRow& run);
  // Facts of `files` for a check that is not stored (Views::removal_impact): from the cache, a file it lacks
  // is analyzed here and not cached, so update() stays the only writer of the facts table.
  IndexFacts cached_facts(const std::vector<CodeFile>& files, ICodeAnalyzer* analyzer);
  // The facts of a file by its content (CodeFile::hash), whichever analyzer made them; nullptr when none did yet.
  const FileFacts* facts_of(const std::string& content_hash);

 private:
  Index(fs::path root, Db db) : root_(std::move(root)), db_(std::move(db)) {}
  VoidResult create_schema();
  void load_facts_cache();
  fs::path root_;
  Db db_;
  std::unique_ptr<project::Schema> schema_;
  std::map<std::string, FileFacts> facts_cache_;  // by content hash
  bool facts_loaded_ = false;
  std::string last_fingerprint_;
  std::string last_service_fingerprint_;
};

}  // namespace kk::analysis
