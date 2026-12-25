#include "kk/analysis/index.hpp"

#include <expected>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/db.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

using json = nlohmann::json;

namespace {

constexpr std::string_view kDdl = R"SQL(
CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE IF NOT EXISTS blocks(
  id TEXT PRIMARY KEY, parent TEXT, kind TEXT NOT NULL,
  purpose TEXT NOT NULL, thread TEXT, est TEXT,
  depth INTEGER NOT NULL, dir TEXT NOT NULL,
  card_hash TEXT NOT NULL, api_hash TEXT, api_frozen_hash TEXT,
  status TEXT NOT NULL DEFAULT 'design', updated_at INTEGER);
CREATE TABLE IF NOT EXISTS ports(
  block TEXT NOT NULL REFERENCES blocks(id) ON DELETE CASCADE,
  name TEXT NOT NULL, dir TEXT NOT NULL,
  type TEXT, signature TEXT, line INTEGER,
  PRIMARY KEY(block, name));
CREATE TABLE IF NOT EXISTS links(
  id INTEGER PRIMARY KEY,
  src_block TEXT NOT NULL, src_port TEXT,
  dst_block TEXT NOT NULL, dst_port TEXT,
  kind TEXT NOT NULL,
  via TEXT, sync TEXT, rate TEXT,
  thread_src TEXT, thread_dst TEXT,
  declared_in TEXT NOT NULL, line INTEGER);
CREATE TABLE IF NOT EXISTS invariants(block TEXT, idx INTEGER, text TEXT, PRIMARY KEY(block, idx));
CREATE TABLE IF NOT EXISTS history(block TEXT, ticket TEXT, summary TEXT, ts INTEGER);
CREATE TABLE IF NOT EXISTS files(path TEXT PRIMARY KEY, block TEXT, role TEXT, hash TEXT, lines INTEGER);
CREATE TABLE IF NOT EXISTS symbols(id INTEGER PRIMARY KEY, file TEXT, block TEXT,
  name TEXT, kind TEXT, line INTEGER, exported INTEGER);
CREATE TABLE IF NOT EXISTS code_refs(from_block TEXT, from_file TEXT, line INTEGER,
  to_block TEXT, to_role TEXT, kind TEXT);
CREATE TABLE IF NOT EXISTS drift(block TEXT, code TEXT, severity TEXT,
  message TEXT, file TEXT, line INTEGER, col INTEGER);
CREATE TABLE IF NOT EXISTS tickets(id TEXT PRIMARY KEY, kind TEXT, status TEXT,
  origin TEXT, current_block TEXT, created_at INTEGER, closed_at INTEGER, title TEXT);
CREATE TABLE IF NOT EXISTS runs(id INTEGER PRIMARY KEY, ticket TEXT, role TEXT,
  block TEXT, provider TEXT, model TEXT, tier TEXT, attempt INTEGER,
  input_tokens INTEGER, output_tokens INTEGER,
  cache_write_tokens INTEGER, cache_read_tokens INTEGER,
  cost_usd REAL, duration_ms INTEGER, steps INTEGER,
  outcome TEXT, ts INTEGER, journal TEXT UNIQUE,
  cache_write_1h_tokens INTEGER, session_cost INTEGER);
CREATE TABLE IF NOT EXISTS probes(link_id INTEGER, metric TEXT, n INTEGER,
  min REAL, max REAL, avg REAL, last REAL, run TEXT, ts INTEGER, link TEXT);
CREATE VIRTUAL TABLE IF NOT EXISTS search USING fts5(block, purpose, inv, hist, body);
CREATE TABLE IF NOT EXISTS test_results(block TEXT PRIMARY KEY,
  contract_pass INTEGER, contract_total INTEGER, unit_pass INTEGER, unit_total INTEGER,
  integration_pass INTEGER, integration_total INTEGER, build_failed INTEGER,
  fresh INTEGER, failures TEXT, ts INTEGER);
CREATE TABLE IF NOT EXISTS facts(hash TEXT PRIMARY KEY, json TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS links_src ON links(src_block);
CREATE INDEX IF NOT EXISTS links_dst ON links(dst_block);
CREATE INDEX IF NOT EXISTS blocks_parent ON blocks(parent);
CREATE INDEX IF NOT EXISTS files_block ON files(block);
CREATE INDEX IF NOT EXISTS code_refs_from ON code_refs(from_block);
CREATE INDEX IF NOT EXISTS runs_ticket ON runs(ticket);
CREATE INDEX IF NOT EXISTS runs_block ON runs(block);
)SQL";

}  // namespace

Result<std::unique_ptr<Index>> Index::open(const fs::path& project_root) {
  auto root = base::normalize(project_root);
  if (auto r = project::ensure_karkas_dir(root); !r) return std::unexpected(r.error());
  return open_at(root, project::karkas_dir(root) / "index.db");
}

Result<std::unique_ptr<Index>> Index::open_at(const fs::path& project_root, const fs::path& db_file) {
  auto try_open = [&]() -> Result<std::unique_ptr<Index>> {
    auto db = Db::open(db_file);
    if (!db) return std::unexpected(db.error());
    std::unique_ptr<Index> idx(new Index(base::normalize(project_root), std::move(*db)));
    if (auto r = idx->create_schema(); !r) return std::unexpected(r.error());
    return idx;
  };
  std::error_code ec;
  const bool existed = fs::exists(db_file, ec);
  auto idx = try_open();
  if (!idx && existed) {
    // Derived index cache is corrupted or unreadable (inv: deleting index.db loses no information):
    // remove it and rebuild from scratch rather than failing or aborting.
    spdlog::warn("index: {} is unreadable ({}), recreating from scratch", db_file.string(), idx.error().message);
    for (const char* suffix : {"", "-wal", "-shm"}) {
      fs::path f = db_file;
      f += suffix;
      fs::remove(f, ec);
    }
    if (!fs::exists(db_file, ec)) return try_open();
  }
  return idx;
}

VoidResult Index::create_schema() {
  if (auto r = db_.exec("PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON; PRAGMA synchronous=NORMAL;"); !r) return r;
  // Recreate the derived database when its layout version changed.
  bool has_meta = false;
  {
    auto s = db_.prepare("SELECT name FROM sqlite_master WHERE type='table' AND name='meta'");
    if (!s) return std::unexpected(s.error());
    has_meta = s->step();
    if (!s->error().empty()) return kk::fail("sqlite", s->error());
  }
  if (has_meta) {
    std::string v;
    {
      auto s = db_.prepare("SELECT value FROM meta WHERE key='schema_version'");
      if (!s) return std::unexpected(s.error());
      v = s->step() ? s->text(0) : "";
      if (!s->error().empty()) return kk::fail("sqlite", s->error());
    }  // finished here: a statement still open keeps its tables locked against DROP
    if (v != kDbSchemaVersion) {
      spdlog::info("index: schema version {} -> {}, rebuilding", v, kDbSchemaVersion);
      std::vector<std::string> tables;
      {
        auto t = db_.prepare("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' AND name NOT LIKE 'search_%'");
        if (!t) return std::unexpected(t.error());
        while (t->step()) tables.push_back(t->text(0));
        if (!t->error().empty()) return kk::fail("sqlite", t->error());
      }
      for (const auto& name : tables) {
        if (auto r = db_.exec("DROP TABLE IF EXISTS \"" + name + "\""); !r) return r;
      }
    }
  }
  if (auto r = db_.exec(kDdl); !r) return r;
  auto s = db_.prepare("INSERT OR REPLACE INTO meta(key, value) VALUES('schema_version', ?)");
  if (!s) return std::unexpected(s.error());
  s->bind(1, kDbSchemaVersion);
  return s->run();
}

std::vector<project::Issue> Index::issues() {
  std::vector<project::Issue> out;
  auto s = db_.q("SELECT block, code, severity, message, file, line, col FROM drift ORDER BY rowid");
  while (s.step()) {
    project::Issue i;
    i.block = s.text(0);
    i.code = s.text(1);
    auto sev = s.text(2);
    i.severity = sev.empty() ? 'E' : sev[0];
    i.message = s.text(3);
    i.loc.file = s.text(4);
    i.loc.line = static_cast<int>(s.i64(5));
    i.loc.col = static_cast<int>(s.i64(6));
    out.push_back(std::move(i));
  }
  return out;
}

}  // namespace kk::analysis
