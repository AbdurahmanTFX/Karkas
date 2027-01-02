#include "kk/analysis/index.hpp"

#include "tables.hpp"
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <ratio>
#include <spdlog/spdlog.h>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/commands.hpp"
#include "kk/analysis/db.hpp"
#include "kk/base/error.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/page.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// Fingerprints (ADR 0029). The code part — cards, code, approvals, tests, the analyzer's version —
// decides whether the code is analyzed and checked again; the service part — tickets, changes,
// probes, run journals, written by every agent run — only refreshes its own tables.
std::string as_text(const FileBuild& b) {
  std::string out = b.lang;
  for (const auto& [name, value] : b.macros) out += fmt::format("\n{}={}", name, value);
  for (const auto& [inc, files] : b.includes) out += "\n" + inc + " " + base::join(files, " ");
  return out;
}

std::string code_fingerprint(const fs::path& root, const project::Schema& schema, const std::vector<CodeFile>& files, const std::string& analyzer_version) {
  std::vector<std::pair<std::string, std::string>> fp;
  fp.emplace_back("project.ksl", file_fingerprint(root / "project.ksl"));
  for (const auto& b : schema.blocks) fp.emplace_back("card:" + b.id, file_fingerprint(root / b.dir / "block.ksl"));
  for (const auto& i : schema.issues) fp.emplace_back("issue:" + i.str(), "");
  for (const auto& f : files) {
    fp.emplace_back("file:" + f.path, f.hash + f.role + f.block);
    if (f.build) fp.emplace_back("build:" + f.path, as_text(*f.build));
    if (f.foreign || !project::is_html_file(f.path)) continue;  // D11 depends on what the page loads, also when that is no code
    for (const auto& r : project::page_refs(base::read_file(root / f.path).value_or(""))) {
      const auto to = project::page_ref_file(f.path, r.target);
      std::error_code ec;
      if (!to.empty()) fp.emplace_back("loads:" + f.path + ":" + to, fs::exists(root / to, ec) ? "1" : "0");
    }
  }
  // Notes (docs/adr/0038): the links come from the texts, so a text that changed is a schema that changed.
  if (project::is_notes_project(schema.project)) {
    for (const auto& b : schema.blocks) {
      if (auto nf = project::note_file(b); !nf.empty()) fp.emplace_back("note:" + nf, file_fingerprint(root / nf));
    }
  }
  fp.emplace_back("approvals", file_fingerprint(project::StateStore(root).approvals_file()));
  fp.emplace_back("tests", file_fingerprint(project::StateStore(root).tests_file()));
  fp.emplace_back("cmake", file_fingerprint(root / "CMakeLists.txt"));
  fp.emplace_back("analyzer", analyzer_version);
  fp.emplace_back("version", std::string(kDbSchemaVersion));
  return base::combine_hashes(std::move(fp));
}

std::string service_fingerprint(const fs::path& root) {
  const auto karkas = project::karkas_dir(root);
  std::vector<std::pair<std::string, std::string>> sfp;
  sfp.emplace_back("tickets", dir_fingerprint(karkas / "tickets"));
  sfp.emplace_back("changes", dir_fingerprint(karkas / "changes"));
  sfp.emplace_back("probes", dir_fingerprint(karkas / "probes"));
  sfp.emplace_back("runs", dir_fingerprint(karkas / "runs"));
  sfp.emplace_back("session costs", file_fingerprint(karkas / "mcp" / "launch" / "costs.jsonl"));  // ADR 0031
  return base::combine_hashes(std::move(sfp));
}

double ms_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// `steps` in one transaction: all of it or nothing.
VoidResult in_transaction(Db& db, const std::function<VoidResult()>& steps) {
  if (auto r = db.begin(); !r) return r;
  auto r = steps();
  if (r) r = db.commit();
  if (!r) db.rollback();
  return r;
}

json facts_to_json(const FileFacts& f) {
  json syms = json::array();
  for (const auto& s : f.symbols) {
    syms.push_back(json{{"n", s.name}, {"k", s.kind}, {"l", s.line}, {"e", s.exported}, {"p", s.params},
                        {"s", s.scope}, {"v", s.pure_virtual}, {"g", s.signature}, {"a", s.access}});
  }
  json refs = json::array();
  for (const auto& r : f.refs) {
    refs.push_back(json{{"l", r.line}, {"k", r.kind}, {"t", r.target}, {"y", r.system}, {"s", r.scope}});
    if (!r.on.empty()) refs.back()["o"] = r.on;
  }
  json defs = json::array();
  for (const auto& d : f.defs) {
    json one{{"n", d.name}, {"k", d.kind}, {"f", d.from}, {"t", d.to}, {"h", d.hash}};
    for (const auto& [key, list] : {std::pair("c", &d.calls), std::pair("u", &d.uses), std::pair("a", &d.also), std::pair("s", &d.flows), std::pair("w", &d.writes)}) {
      if (!list->empty()) one[key] = *list;
    }
    if (d.hidden) one["x"] = true;
    defs.push_back(std::move(one));
  }
  return json{{"symbols", syms}, {"refs", refs}, {"defs", defs}, {"rest", f.rest}};
}

FileFacts facts_from_json(const json& j) {
  FileFacts f;
  for (const auto& s : j.value("symbols", json::array())) {
    f.symbols.push_back(SymbolFact{s.value("n", ""), s.value("k", ""), s.value("l", 0), s.value("e", false),
                                   s.value("p", -1), s.value("s", ""), s.value("v", false), s.value("g", ""),
                                   s.value("a", "")});
  }
  for (const auto& r : j.value("refs", json::array())) {
    f.refs.push_back(RefFact{r.value("l", 0), r.value("k", ""), r.value("t", ""), r.value("y", false), r.value("s", ""), r.value("o", "")});
  }
  using List = std::vector<std::string>;
  for (const auto& d : j.value("defs", json::array())) {
    f.defs.push_back(DefFact{d.value("n", ""), d.value("k", ""), d.value("f", 0), d.value("t", 0), d.value("h", ""), d.value("c", List{}),
                             d.value("u", List{}), d.value("a", List{}), d.value("s", List{}), d.value("w", List{}), d.value("x", false)});
  }
  f.rest = j.value("rest", "");
  return f;
}

// The facts of a file as the index keeps them. Bytes that are no UTF-8 are replaced there, and nobody goes by other names than the next run.
std::string facts_text(ICodeAnalyzer& analyzer, const CodeFile& f, const std::string& code) { return base::dump_json(facts_to_json(analyzer.analyze(f, code))); }

// What the facts of a file are made from: its text, its name, which says the language, whether others see it, and what the build says of its
// language and its macros (docs/adr/0133). The analyzer comes last.
std::string facts_key(const CodeFile& f, std::string_view analyzer) {
  std::string told;
  // What the name says already is no news: with a new build only the headers are read again.
  const auto lang = f.build && f.build->lang != language_by_name(f.path) ? f.build->lang : std::string();
  if (f.build && (!lang.empty() || !f.build->macros.empty())) {
    told = lang;
    for (const auto& [name, value] : f.build->macros) told += fmt::format(" {}={}", name, value);
    told = base::xxh3_hex(told) + ":";
  }
  return fmt::format("{}@{}{}{}@{}", f.hash, told, f.role == "api" ? "api:" : "", f.path, analyzer);
}

// Drops the facts nobody will ask for: of old files and other analyzers, all but the newest, as many as there are files.
VoidResult drop_old_facts(Db& db, const std::vector<CodeFile>& files, const std::string& analyzer_version) {
  for (const char* sql : {"CREATE TEMP TABLE IF NOT EXISTS present(hash TEXT PRIMARY KEY)", "DELETE FROM present"}) {
    if (auto r = db.exec(sql); !r) return r;
  }
  for (const auto& f : files) {
    auto s = db.q("INSERT OR IGNORE INTO present(hash) VALUES(?)");
    s.bind(1, facts_key(f, analyzer_version));
    if (auto r = s.run(); !r) return std::unexpected(r.error());
  }
  auto s = db.q("DELETE FROM facts WHERE hash NOT IN (SELECT hash FROM present) AND rowid NOT IN "
                "(SELECT rowid FROM facts WHERE hash NOT IN (SELECT hash FROM present) ORDER BY rowid DESC LIMIT ?)");
  s.bind(1, static_cast<std::int64_t>(files.size()));
  if (auto r = s.run(); !r) return std::unexpected(r.error());
  return {};
}

}  // namespace

Result<UpdateStats> Index::update(const UpdateOptions& opts) {
  auto t0 = std::chrono::steady_clock::now();
  UpdateStats stats;
  stats.full = opts.full;

  auto schema = project::load_schema(root_);
  if (!schema) return std::unexpected(schema.error());
  project::StateStore store(root_);
  auto state = store.load();
  if (!state) return std::unexpected(state.error());
  auto files = collect_code_files(*schema);
  stats.blocks = static_cast<int>(schema->blocks.size());
  stats.files = static_cast<int>(files.size());

  const std::string analyzer_version = opts.analyzer != nullptr ? opts.analyzer->version() : std::string("no");
  const std::string fingerprint = code_fingerprint(root_, *schema, files, analyzer_version);
  const std::string service = service_fingerprint(root_);
  if (last_fingerprint_.empty()) {
    auto s = db_.q("SELECT value FROM meta WHERE key='fingerprint'");
    if (s.step()) last_fingerprint_ = s.text(0);
    auto s2 = db_.q("SELECT value FROM meta WHERE key='service_fingerprint'");
    if (s2.step()) last_service_fingerprint_ = s2.text(0);
  }
  schema_ = std::make_unique<project::Schema>(*schema);

  auto done = [&] {
    last_fingerprint_ = fingerprint;
    last_service_fingerprint_ = service;
    stats.changed = true;
    stats.ms = ms_since(t0);
  };
  if (!opts.full && fingerprint == last_fingerprint_) {
    stats.ms = ms_since(t0);
    if (service == last_service_fingerprint_) return stats;
    // Only tickets, changes, probes or journals changed: no code is analyzed or checked.
    if (auto r = in_transaction(db_, [&] { return tables::refresh_service(*this, root_, service); }); !r) return std::unexpected(r.error());
    done();
    stats.service_only = true;
    spdlog::debug("index: tickets, changes, probes or runs only, {:.1f} ms", stats.ms);
    return stats;
  }

  // Code facts, cached by content hash.
  IndexFacts facts;
  facts.state = &*state;
  std::vector<std::pair<std::string, std::string>> new_facts;  // as the file of the index has them
  if (opts.analyzer != nullptr) {
    for (const auto& f : files) {
      if (f.foreign) continue;
      const std::string key = facts_key(f, analyzer_version);  // facts of another analyzer are not reused
      const FileFacts* known = opts.full ? nullptr : stored(key);
      if (known == nullptr) {
        auto text = base::read_file(root_ / f.path);
        if (!text) continue;
        const auto& [at, said] = new_facts.emplace_back(key, facts_text(*opts.analyzer, f, *text));
        ++stats.analyzed;
        known = &(facts_cache_[at] = facts_from_json(json::parse(said)));
      }
      facts.facts[f.path] = *known;
    }
  }
  facts.files = files;
  for (const auto& b : schema->blocks) {
    if (b.has_code()) facts.api_hash[b.id] = block_api_hash(files, b.id);
  }

  // Checks: KSL (E/W/S) + drift (D).
  auto issues = project::check_schema(*schema);
  CheckOutput check_out;
  if (opts.analyzer != nullptr) check_out = opts.analyzer->check(*schema, facts);
  issues.insert(issues.end(), check_out.issues.begin(), check_out.issues.end());

  const Contents contents{*schema, *state, files, facts, issues, check_out.refs, schema->links()};
  auto written = in_transaction(db_, [&]() -> VoidResult {
    if (auto r = tables::clear(db_); !r) return r;
    for (const auto& [h, said] : new_facts) {
      auto s = db_.q("INSERT OR REPLACE INTO facts(hash, json) VALUES(?, ?)");
      s.bind(1, h).bind(2, said);
      if (auto r = s.run(); !r) return std::unexpected(r.error());
    }
    if (!new_facts.empty()) {
      if (auto r = drop_old_facts(db_, files, analyzer_version); !r) return r;
    }
    for (auto* step : {tables::write_blocks, tables::write_links, tables::write_code, tables::write_issues, tables::write_tests}) {
      if (auto r = step(db_, contents); !r) return r;
    }
    if (auto r = tables::refresh_service(*this, root_, service); !r) return r;
    return tables::write_meta(db_, contents, {{"fingerprint", fingerprint}});
  });
  if (!written) return std::unexpected(written.error());
  done();
  spdlog::debug("index: {} blocks, {} files, {} analyzed, {:.1f} ms", stats.blocks, stats.files, stats.analyzed, stats.ms);
  return stats;
}

// Only what is asked for is read: as many facts of old files are kept as there are files.
const FileFacts* Index::stored(const std::string& key) {
  if (const auto it = facts_cache_.find(key); it != facts_cache_.end()) return &it->second;
  auto s = db_.q("SELECT json FROM facts WHERE hash=?");
  s.bind(1, key);
  if (!s.step()) return nullptr;
  try {
    return &facts_cache_.emplace(key, facts_from_json(json::parse(s.text(0)))).first->second;
  } catch (const json::exception&) {
    return nullptr;
  }
}

VoidResult Index::take_facts(const fs::path& db_file) {
  std::error_code ec;
  if (!fs::exists(db_file, ec)) return kk::fail("index", "no index at " + db_file.string());  // ATTACH would make one
  auto attach = db_.q("ATTACH DATABASE ? AS other");
  attach.bind(1, db_file.string());
  if (auto r = attach.run(); !r) return r;
  auto taken = db_.exec("INSERT OR IGNORE INTO main.facts(hash, json) SELECT hash, json FROM other.facts");
  if (auto r = db_.exec("DETACH DATABASE other"); taken && !r) return r;
  return taken;
}

IndexFacts Index::cached_facts(const std::vector<CodeFile>& files, ICodeAnalyzer* analyzer) {
  IndexFacts facts;
  facts.files = files;
  if (analyzer == nullptr) return facts;
  const std::string version = analyzer->version();
  for (const auto& f : files) {
    if (f.foreign) continue;
    if (const auto* known = stored(facts_key(f, version)); known != nullptr) {
      facts.facts[f.path] = *known;
    } else if (auto text = base::read_file(root_ / f.path)) {
      facts.facts[f.path] = facts_from_json(json::parse(facts_text(*analyzer, f, *text)));
    }
  }
  return facts;
}

const FileFacts* Index::facts_of(const CodeFile& f) {
  const auto any = facts_key(f, "");
  if (const auto it = facts_cache_.lower_bound(any); it != facts_cache_.end() && it->first.starts_with(any)) return &it->second;
  auto s = db_.q("SELECT hash FROM facts WHERE hash >= ? AND hash < ? LIMIT 1");
  s.bind(1, any).bind(2, any.substr(0, any.size() - 1) + "A");  // the sign after "@"
  return s.step() ? stored(s.text(0)) : nullptr;
}

}  // namespace kk::analysis
