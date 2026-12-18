#include "kk/index/index.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

#include "kk/core/notes.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/page.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/hash.hpp"

namespace kk::index {

using json = nlohmann::json;

namespace {

// The tokens and cost of the session(s) that served one run, summed over its rows of .karkas/mcp/launch/costs.jsonl (the
// launcher writes one row per session it started, docs/adr/0029/0031; a row without cost_usd: no known price, 0090).
struct SessionCost {
  std::int64_t input = 0, output = 0, cache_write = 0, cache_write_1h = 0, cache_read = 0;
  double usd = 0;
};

std::map<std::string, SessionCost> read_session_costs(const fs::path& file) {
  std::map<std::string, SessionCost> out;
  auto text = core::read_file(file);
  if (!text) return out;
  for (const auto& line : core::split(*text, '\n')) {
    auto j = json::parse(line, nullptr, false);
    if (!j.is_object() || !j.contains("run") || !j["run"].is_string()) continue;
    auto& sc = out[j["run"].get<std::string>()];
    sc.usd += j.value("cost_usd", 0.0);
    if (j.contains("usage") && j["usage"].is_object()) {
      const auto& u = j["usage"];
      sc.input += u.value("input_tokens", std::int64_t{0});
      sc.output += u.value("output_tokens", std::int64_t{0});
      sc.cache_write += u.value("cache_creation_input_tokens", std::int64_t{0});
      sc.cache_read += u.value("cache_read_input_tokens", std::int64_t{0});
      if (u.contains("cache_creation") && u["cache_creation"].is_object()) {
        sc.cache_write_1h += u["cache_creation"].value("ephemeral_1h_input_tokens", std::int64_t{0});
      }
    }
  }
  return out;
}

void apply_session_cost(RunRow& r, const SessionCost& sc) {
  r.input_tokens = sc.input;
  r.output_tokens = sc.output;
  r.cache_write_tokens = sc.cache_write;
  r.cache_write_1h_tokens = sc.cache_write_1h;
  r.cache_read_tokens = sc.cache_read;
  r.cost_usd = sc.usd;
  r.session_cost = true;
}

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

constexpr std::string_view kSkeletonMarker = "karkas:skeleton";

json facts_to_json(const FileFacts& f) {
  json syms = json::array();
  for (const auto& s : f.symbols) {
    syms.push_back(json{{"n", s.name}, {"k", s.kind}, {"l", s.line}, {"e", s.exported}, {"p", s.params},
                        {"s", s.scope}, {"v", s.pure_virtual}, {"g", s.signature}, {"a", s.access}});
  }
  json refs = json::array();
  for (const auto& r : f.refs) {
    refs.push_back(json{{"l", r.line}, {"k", r.kind}, {"t", r.target}, {"y", r.system}, {"s", r.scope}});
  }
  return json{{"symbols", syms}, {"refs", refs}};
}

FileFacts facts_from_json(const json& j) {
  FileFacts f;
  for (const auto& s : j.value("symbols", json::array())) {
    f.symbols.push_back(SymbolFact{s.value("n", ""), s.value("k", ""), s.value("l", 0), s.value("e", false),
                                   s.value("p", -1), s.value("s", ""), s.value("v", false), s.value("g", ""),
                                   s.value("a", "")});
  }
  for (const auto& r : j.value("refs", json::array())) {
    f.refs.push_back(RefFact{r.value("l", 0), r.value("k", ""), r.value("t", ""), r.value("y", false), r.value("s", "")});
  }
  return f;
}

std::string role_of(const core::Dirs& dirs, const fs::path& rel_in_block) {
  auto first = rel_in_block.begin() != rel_in_block.end() ? rel_in_block.begin()->string() : "";
  if (first == dirs.api) return "api";
  if (first == dirs.impl) return "impl";
  if (first == dirs.tests) return "test";
  if (first == dirs.mocks) return "mock";
  // Greenfield blocks in languages without C/C++ headers (JS/TS, Python, Go, Rust, ...) keep their
  // files directly under blocks/<id>/ (MLANG-03).
  if (core::is_interface_file(rel_in_block)) return "api";
  if (core::is_contract_file(rel_in_block) || core::is_page_file(rel_in_block)) return "impl";
  return "other";
}

void add_files_under(const core::Schema& schema, const fs::path& dir, const std::string& block,
                     const std::function<std::string(const fs::path&)>& role, std::vector<CodeFile>& out) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  std::vector<fs::path> paths;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const auto& p = it->path();
    if (it->is_directory(ec) && p.filename().string().starts_with(".")) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file(ec) && (core::is_code_file(p) || core::is_page_file(p))) paths.push_back(p);
  }
  std::sort(paths.begin(), paths.end());
  for (const auto& p : paths) {
    auto text = core::read_file(p);
    if (!text) continue;
    CodeFile f;
    f.path = core::rel_str(schema.root, p);
    f.block = block;
    f.role = role(p);
    f.hash = xxh3_hex(*text);
    f.lines = static_cast<int>(std::count(text->begin(), text->end(), '\n'));
    f.skeleton = text->find(kSkeletonMarker) != std::string::npos;
    out.push_back(std::move(f));
  }
}

// Files listed by "files" of an imported block: headers (and the interface files of other languages:
// .pyi, .d.ts, .mli) are its api, the rest its impl; a file of a language without headers is impl
// whose public names the analyzer marks exported (ADR 0051). Listed files that are not code (data,
// configuration; ADR 0027) belong to the block but are no code facts.
void add_listed_files(const core::Schema& schema, const core::Block& b, std::vector<CodeFile>& out) {
  for (const auto& rel : b.file_list()) {
    auto p = schema.root / rel;
    if (!core::is_code_file(p)) continue;
    auto text = core::read_file(p);
    if (!text) continue;  // E09 reports it
    CodeFile f;
    f.path = rel;
    f.block = b.id;
    f.role = core::is_interface_file(p) ? "api" : "impl";
    f.hash = xxh3_hex(*text);
    f.lines = static_cast<int>(std::count(text->begin(), text->end(), '\n'));
    f.skeleton = text->find(kSkeletonMarker) != std::string::npos;
    out.push_back(std::move(f));
  }
}

std::string file_fingerprint(const fs::path& p) {
  std::error_code ec;
  if (!fs::exists(p, ec)) return "-";
  auto text = core::read_file(p);
  return text ? xxh3_hex(*text) : "?";
}

// Names + sizes + mtimes of the files in a folder (cheap change detector).
std::string dir_fingerprint(const fs::path& dir) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return "-";
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (!e.is_regular_file(ec)) continue;
    auto t = fs::last_write_time(e.path(), ec).time_since_epoch().count();
    items.emplace_back(e.path().filename().string(), fmt::format("{}:{}", e.file_size(ec), t));
  }
  return combine_hashes(std::move(items));
}

std::int64_t mtime_s(const fs::path& p) {
  std::error_code ec;
  auto t = fs::last_write_time(p, ec);
  if (ec) return 0;
  auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
  return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

core::BlockStatus compute_status(const core::Block& b, const std::vector<const CodeFile*>& files,
                                 const ProjectState& st, bool drift_error, const std::string& api_hash,
                                 const std::string& code_hash, bool listed_exist) {
  using core::BlockStatus;
  if (drift_error) return BlockStatus::Drift;
  if (st.review.contains(b.id)) return BlockStatus::NeedsReview;
  if (auto it = st.tests.find(b.id); it != st.tests.end() && it->second.code_hash == code_hash) {
    const auto& r = it->second;
    if (r.build_failed || r.failed() > 0) return BlockStatus::Failing;
    if (r.total() > 0) return BlockStatus::Passing;
  }
  bool impl = false;
  bool contract = false;
  for (const auto* f : files) {
    if (f->role == "impl" && !f->skeleton) impl = true;
    if (f->role == "test" && f->path.find("/" + std::string("contract") + "/") != std::string::npos) contract = true;
  }
  if (impl) return BlockStatus::Implemented;
  // Imported code (header-only modules included): it exists, so it is implemented.
  if (b.external() && std::any_of(files.begin(), files.end(), [](const CodeFile* f) { return f->role == "api" && !f->skeleton; })) {
    return BlockStatus::Implemented;
  }
  // An imported block of data or configuration only (hypridle.conf, a dunstrc): its files exist.
  if (b.external() && files.empty() && listed_exist) return BlockStatus::Implemented;
  if (contract) return BlockStatus::TestsReady;
  auto fz = st.frozen_api.find(b.id);
  if (fz != st.frozen_api.end() && !api_hash.empty() && fz->second == api_hash) return BlockStatus::ApiFrozen;
  return BlockStatus::Design;
}

}  // namespace

// --- free helpers --------------------------------------------------------------------------

std::vector<CodeFile> collect_code_files(const core::Schema& schema) {
  std::vector<CodeFile> out;
  const auto& dirs = schema.project.dirs;
  for (const auto& b : schema.blocks) {
    if (!b.has_code()) continue;
    auto dir = schema.root / b.dir;
    add_files_under(schema, dir, b.id, [&](const fs::path& p) { return role_of(dirs, p.lexically_relative(dir)); },
                    out);
    if (b.external()) add_listed_files(schema, b, out);
  }
  // Integration tests of groups: tests/integration/<group id>/ (12.3).
  auto integ = schema.root / "tests" / "integration";
  std::error_code ec;
  if (fs::is_directory(integ, ec)) {
    for (const auto& e : fs::directory_iterator(integ, ec)) {
      if (!e.is_directory(ec)) continue;
      std::string id = e.path().filename().string();
      add_files_under(schema, e.path(), id, [](const fs::path&) { return std::string("test"); }, out);
    }
  }
  std::sort(out.begin(), out.end(), [](const CodeFile& a, const CodeFile& b) { return a.path < b.path; });
  return out;
}

std::string block_code_hash(const std::vector<CodeFile>& files, std::string_view block) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& f : files) {
    if (f.block == block) items.emplace_back(f.path, f.hash);
  }
  return combine_hashes(std::move(items));
}

std::string block_test_hash(const core::Schema& schema, const std::vector<CodeFile>& files, std::string_view block) {
  return block_test_hash(schema.links(), files, block);
}

std::string block_test_hash(const std::vector<core::LinkInfo>& links, const std::vector<CodeFile>& files, std::string_view block) {
  std::set<std::string> deps;
  for (const auto& l : links) {
    if (l.src_block == block) deps.insert(l.dst_block);
    if (l.dst_block == block) deps.insert(l.src_block);
  }
  std::vector<std::pair<std::string, std::string>> items;
  items.emplace_back(std::string(block), block_code_hash(files, block));
  for (const auto& d : deps) {
    if (d == block) continue;
    if (auto h = block_api_hash(files, d); !h.empty()) items.emplace_back(d + ":api", h);
  }
  return combine_hashes(std::move(items));
}

std::string block_api_hash(const std::vector<CodeFile>& files, std::string_view block) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& f : files) {
    if (f.block == block && f.role == "api") items.emplace_back(f.path, f.hash);
  }
  if (items.empty()) return {};
  return combine_hashes(std::move(items));
}

std::string l0_hash(const core::Schema& schema) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto* b : schema.top_level()) {
    items.emplace_back(b->id, std::string(b->kind_name()) + "|" + b->purpose.value);
  }
  for (const auto& l : schema.links()) {
    auto top = [](const std::string& id) { return core::split(id, '.').front(); };
    auto a = top(l.src_block);
    auto c = top(l.dst_block);
    if (a != c) items.emplace_back("link:" + a + "->" + c, std::string(core::to_string(l.kind)));
  }
  return combine_hashes(std::move(items));
}

std::string card_text_without_comments(core::Block b) {
  core::Trivia none;
  b.header = none;
  b.tail.clear();
  for (auto* s : {&b.purpose, &b.kind_text, &b.thread, &b.est}) s->trivia = none;
  for (auto& p : b.ports) p.trivia = none;
  for (auto& c : b.calls) c.trivia = none;
  for (auto& u : b.uses) u.trivia = none;
  for (auto& s : b.states) s.trivia = none;
  for (auto& i : b.invs) i.trivia = none;
  for (auto& n : b.notes) n.trivia = none;
  for (auto& h : b.hist) h.trivia = none;
  return core::write_block(b);
}

std::string DriftRow::str() const {
  std::string loc = file;
  if (line > 0) loc += fmt::format(":{}", line);
  return fmt::format("drift {} {} {}{}{}", severity, code, block.empty() ? "-" : block,
                     loc.empty() ? "" : " " + loc, " " + message);
}

std::string ProbeRow::anomaly() const {
  auto m = core::to_lower(metric);
  if (core::contains(m, "fill") && n > 0 && min <= 0.0 && max > 0.0) return "min0";
  if ((core::contains(m, "drop") || core::contains(m, "overrun") || core::contains(m, "underrun") ||
       core::contains(m, "error")) &&
      max > 0.0) {
    return "nonzero";
  }
  return {};
}

std::string ProbeRow::str() const {
  auto num = [](double v) {
    if (v == static_cast<double>(static_cast<long long>(v))) return fmt::format("{}", static_cast<long long>(v));
    return fmt::format("{:.3g}", v);
  };
  std::string s = fmt::format("{} {} min={} avg={} max={}", link, metric, num(min), num(avg), num(max));
  auto a = anomaly();
  if (!a.empty()) s += " anomaly=" + a;
  return s;
}

// --- Snapshot helpers ----------------------------------------------------------------------

const BlockRow* Snapshot::block(std::string_view id) const {
  auto it = std::lower_bound(blocks.begin(), blocks.end(), id,
                             [](const BlockRow& b, std::string_view v) { return b.id < v; });
  return (it != blocks.end() && it->id == id) ? &*it : nullptr;
}

std::vector<const PortRow*> Snapshot::ports_of(std::string_view id) const {
  std::vector<const PortRow*> out;
  for (const auto& p : ports) {
    if (p.block == id) out.push_back(&p);
  }
  return out;
}

const PortRow* Snapshot::port(std::string_view b, std::string_view name) const {
  for (const auto& p : ports) {
    if (p.block == b && p.name == name) return &p;
  }
  return nullptr;
}

const TestRow* Snapshot::test(std::string_view b) const {
  for (const auto& t : tests) {
    if (t.block == b) return &t;
  }
  return nullptr;
}

std::vector<std::string> Snapshot::children_of(std::string_view id) const {
  if (id.empty() || id == "root") return top_level;
  const auto* b = block(id);
  return b != nullptr ? b->children : std::vector<std::string>{};
}

bool Snapshot::under(std::string_view ancestor, std::string_view id) { return core::Schema::is_under(ancestor, id); }

// --- Index ----------------------------------------------------------------------------------

kk::Result<std::unique_ptr<Index>> Index::open(const fs::path& project_root) {
  auto root = core::normalize(project_root);
  if (auto r = ensure_karkas_dir(root); !r) return std::unexpected(r.error());
  return open_at(root, karkas_dir(root) / "index.db");
}

kk::Result<std::unique_ptr<Index>> Index::open_at(const fs::path& project_root, const fs::path& db_file) {
  auto try_open = [&]() -> kk::Result<std::unique_ptr<Index>> {
    auto db = Db::open(db_file);
    if (!db) return std::unexpected(db.error());
    std::unique_ptr<Index> idx(new Index(core::normalize(project_root), std::move(*db)));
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

kk::VoidResult Index::create_schema() {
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

kk::Result<UpdateStats> Index::update(const UpdateOptions& opts) {
  auto t0 = std::chrono::steady_clock::now();
  UpdateStats stats;
  stats.full = opts.full;

  auto schema = core::load_schema(root_);
  if (!schema) return std::unexpected(schema.error());
  StateStore store(root_);
  auto state = store.load();
  if (!state) return std::unexpected(state.error());
  auto files = collect_code_files(*schema);
  stats.blocks = static_cast<int>(schema->blocks.size());
  stats.files = static_cast<int>(files.size());

  // Fingerprints (ADR 0029). The code part — cards, code, approvals, tests, the analyzer's version —
  // decides whether the code is analyzed and checked again; the service part — tickets, changes,
  // probes, run journals, written by every agent run — only refreshes its own tables.
  std::vector<std::pair<std::string, std::string>> fp;
  fp.emplace_back("project.ksl", file_fingerprint(root_ / "project.ksl"));
  for (const auto& b : schema->blocks) fp.emplace_back("card:" + b.id, file_fingerprint(root_ / b.dir / "block.ksl"));
  for (const auto& i : schema->issues) fp.emplace_back("issue:" + i.str(), "");
  for (const auto& f : files) {
    fp.emplace_back("file:" + f.path, f.hash + f.role + f.block);
    if (!core::is_html_file(f.path)) continue;  // D11 depends on what the page loads, also when that is no code
    for (const auto& r : core::page_refs(core::read_file(root_ / f.path).value_or(""))) {
      const auto to = core::page_ref_file(f.path, r.target);
      std::error_code ec;
      if (!to.empty()) fp.emplace_back("loads:" + f.path + ":" + to, fs::exists(root_ / to, ec) ? "1" : "0");
    }
  }
  // Notes (docs/adr/0038): the links come from the texts, so a text that changed is a schema that changed.
  if (core::is_notes_project(schema->project)) {
    for (const auto& b : schema->blocks) {
      if (auto nf = core::note_file(b); !nf.empty()) fp.emplace_back("note:" + nf, file_fingerprint(root_ / nf));
    }
  }
  auto kdir = karkas_dir(root_);
  fp.emplace_back("approvals", file_fingerprint(store.approvals_file()));
  fp.emplace_back("tests", file_fingerprint(store.tests_file()));
  fp.emplace_back("cmake", file_fingerprint(root_ / "CMakeLists.txt"));
  const std::string analyzer_version = opts.analyzer != nullptr ? opts.analyzer->version() : std::string();
  fp.emplace_back("analyzer", opts.analyzer != nullptr ? analyzer_version : std::string("no"));
  fp.emplace_back("version", std::string(kDbSchemaVersion));
  std::string fingerprint = combine_hashes(fp);
  std::vector<std::pair<std::string, std::string>> sfp;
  sfp.emplace_back("tickets", dir_fingerprint(kdir / "tickets"));
  sfp.emplace_back("changes", dir_fingerprint(kdir / "changes"));
  sfp.emplace_back("probes", dir_fingerprint(kdir / "probes"));
  sfp.emplace_back("runs", dir_fingerprint(kdir / "runs"));
  sfp.emplace_back("session costs", file_fingerprint(kdir / "mcp" / "launch" / "costs.jsonl"));  // ADR 0031
  std::string service_fingerprint = combine_hashes(sfp);
  if (last_fingerprint_.empty()) {
    auto s = db_.q("SELECT value FROM meta WHERE key='fingerprint'");
    if (s.step()) last_fingerprint_ = s.text(0);
    auto s2 = db_.q("SELECT value FROM meta WHERE key='service_fingerprint'");
    if (s2.step()) last_service_fingerprint_ = s2.text(0);
  }
  schema_ = std::make_unique<core::Schema>(*schema);

  // The service tables: tickets and probes are read again, run journals not in the table are added.
  auto refresh_service = [&]() -> kk::VoidResult {
    for (const char* t : {"DELETE FROM tickets", "DELETE FROM probes"}) {
      if (auto r = db_.exec(t); !r) return std::unexpected(r.error());
    }
    // Tickets.
    {
      auto ins = db_.q("INSERT OR REPLACE INTO tickets(id, kind, status, origin, current_block, created_at, closed_at, "
                       "title) VALUES(?,?,?,?,?,?,?,?)");
      std::error_code ec;
      std::vector<fs::path> tfiles;
      for (const auto& e : fs::directory_iterator(kdir / "tickets", ec)) {
        if (e.path().extension() == ".ksl") tfiles.push_back(e.path());
      }
      std::sort(tfiles.begin(), tfiles.end());
      for (const auto& p : tfiles) {
        auto text = core::read_file(p);
        if (!text) continue;
        auto t = core::parse_ticket_text(*text, core::rel_str(root_, p));
        if (!t) {
          spdlog::warn("index: {}", t.error().str());
          continue;
        }
        std::string cur;
        for (const auto& e : t->trail) {
          if (e.type != core::TrailEntry::Type::Level) continue;
          cur = e.get("pick").empty() ? e.get("at") : e.get("pick");
        }
        auto mt = mtime_s(p);
        ins.bind(1, t->id).bind(2, t->kind.value).bind(3, t->status.value).bind(4, t->origin.value).bind_opt(5, cur)
            .bind(6, mt).bind(7, t->status.value == "closed" ? mt : 0)
            .bind(8, t->symptom.set ? t->symptom.value : t->task.value);
        if (auto r = ins.run(); !r) return std::unexpected(r.error());
      }
    }

    // Probes: fold raw JSONL into summaries (12.5).
    {
      std::map<std::pair<std::string, std::string>, std::int64_t> link_ids;
      {
        auto s = db_.q("SELECT id, src_block, dst_block FROM links");
        while (s.step()) link_ids.emplace(std::make_pair(s.text(1), s.text(2)), s.i64(0));
      }
      auto ins = db_.q("INSERT INTO probes(link_id, metric, n, min, max, avg, last, run, ts, link) VALUES(?,?,?,?,?,?,?,?,?,?)");
      std::error_code ec;
      std::vector<fs::path> pfiles;
      for (const auto& e : fs::directory_iterator(kdir / "probes", ec)) {
        if (e.path().extension() == ".jsonl") pfiles.push_back(e.path());
      }
      std::sort(pfiles.begin(), pfiles.end());
      for (const auto& p : pfiles) {
        auto text = core::read_file(p);
        if (!text) continue;
        struct Agg {
          std::int64_t n = 0;
          double min = 0, max = 0, sum = 0, last = 0;
        };
        std::map<std::pair<std::string, std::string>, Agg> agg;
        for (const auto& line : core::split(*text, '\n')) {
          try {
            auto j = json::parse(line);
            std::string link = j.value("link", "");
            std::string metric = j.value("metric", "");
            double v = j.value("v", 0.0);
            auto& a = agg[{link, metric}];
            if (a.n == 0) a.min = a.max = v;
            a.min = std::min(a.min, v);
            a.max = std::max(a.max, v);
            a.sum += v;
            a.last = v;
            ++a.n;
          } catch (const json::exception&) {
          }
        }
        auto run = p.stem().string();
        auto ts = mtime_s(p);
        for (const auto& [key, a] : agg) {
          std::int64_t lid = 0;
          auto arrow = key.first.find("->");
          if (arrow != std::string::npos) {
            auto it = link_ids.find({key.first.substr(0, arrow), key.first.substr(arrow + 2)});
            if (it != link_ids.end()) lid = it->second;
          }
          ins.bind(1, lid).bind(2, key.second).bind(3, a.n).bind(4, a.min).bind(5, a.max)
              .bind(6, a.n > 0 ? a.sum / static_cast<double>(a.n) : 0.0).bind(7, a.last).bind(8, run).bind(9, ts)
              .bind(10, key.first);
          if (auto r = ins.run(); !r) return std::unexpected(r.error());
        }
      }
    }

    // Runs: load journals that are not in the table yet (16.1). A run whose turns a Claude Code session
    // launched by Karkas served gets that session's own tokens and cost when the session has ended
    // (.karkas/mcp/launch/costs.jsonl; several rows when the run was started again, docs/adr/0031).
    {
      const auto session_costs = read_session_costs(kdir / "mcp" / "launch" / "costs.jsonl");
      std::set<std::string> known;
      {
        auto s = db_.q("SELECT journal FROM runs WHERE journal IS NOT NULL");
        while (s.step()) known.insert(s.text(0));
      }
      for (const auto& [journal, sc] : session_costs) {
        if (!known.contains(journal)) continue;
        auto u = db_.q(
            "UPDATE runs SET input_tokens=?, output_tokens=?, cache_write_tokens=?, cache_write_1h_tokens=?, "
            "cache_read_tokens=?, cost_usd=?, session_cost=1 WHERE journal=? AND (session_cost IS NOT 1 OR cost_usd != ? OR output_tokens != ?)");
        u.bind(1, sc.input).bind(2, sc.output).bind(3, sc.cache_write).bind(4, sc.cache_write_1h).bind(5, sc.cache_read)
            .bind(6, sc.usd).bind(7, journal).bind(8, sc.usd).bind(9, sc.output);
        if (auto r = u.run(); !r) return std::unexpected(r.error());
      }
      std::error_code ec;
      std::vector<fs::path> jfiles;
      for (const auto& e : fs::directory_iterator(kdir / "runs", ec)) {
        if (e.is_regular_file(ec) && e.path().extension() == ".jsonl") jfiles.push_back(e.path());
      }
      std::sort(jfiles.begin(), jfiles.end());
      for (const auto& p : jfiles) {
        auto name = p.filename().string();
        if (known.contains(name)) continue;
        auto text = core::read_file(p);
        if (!text) continue;
        auto lines = core::split(*text, '\n');
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
          try {
            auto j = json::parse(*it);
            if (j.value("type", "") != "run_end") continue;
            RunRow r;
            r.ticket = j.value("ticket", "");
            r.role = j.value("role", "");
            r.block = j.value("block", "");
            r.provider = j.value("provider", "");
            r.model = j.value("model", "");
            r.tier = j.value("tier", "");
            r.attempt = j.value("attempt", 0);
            r.input_tokens = j.value("input_tokens", std::int64_t{0});
            r.output_tokens = j.value("output_tokens", std::int64_t{0});
            r.cache_write_tokens = j.value("cache_write_tokens", std::int64_t{0});
            r.cache_read_tokens = j.value("cache_read_tokens", std::int64_t{0});
            r.cache_write_1h_tokens = j.value("cache_write_1h_tokens", std::int64_t{0});
            r.cost_usd = j.value("cost_usd", 0.0);
            if (auto sc = session_costs.find(name); sc != session_costs.end()) apply_session_cost(r, sc->second);
            r.duration_ms = j.value("duration_ms", std::int64_t{0});
            r.steps = j.value("steps", 0);
            r.outcome = j.value("outcome", "");
            r.ts = j.value("ts", std::int64_t{0});
            r.journal = name;
            if (auto rr = insert_run(r); !rr) return std::unexpected(rr.error());
          } catch (const json::exception&) {
            continue;
          }
          break;
        }
      }
    }

    auto set = db_.q("INSERT OR REPLACE INTO meta(key, value) VALUES('service_fingerprint', ?)");
    set.bind(1, service_fingerprint);
    return set.run();
  };

  if (!opts.full && fingerprint == last_fingerprint_) {
    if (service_fingerprint != last_service_fingerprint_) {
      // Only tickets, changes, probes or journals changed: no code is analyzed or checked.
      if (auto r = db_.begin(); !r) return std::unexpected(r.error());
      if (auto r = refresh_service(); !r) {
        db_.rollback();
        return std::unexpected(r.error());
      }
      if (auto r = db_.commit(); !r) {
        db_.rollback();
        return std::unexpected(r.error());
      }
      last_service_fingerprint_ = service_fingerprint;
      stats.changed = true;
      stats.service_only = true;
      stats.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      spdlog::debug("index: tickets, changes, probes or runs only, {:.1f} ms", stats.ms);
      return stats;
    }
    stats.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return stats;
  }
  stats.changed = true;

  // Code facts, cached by content hash.
  load_facts_cache();
  IndexFacts facts;
  facts.state = &*state;
  std::vector<std::pair<std::string, FileFacts>> new_facts;
  if (opts.analyzer != nullptr) {
    for (const auto& f : files) {
      const std::string key = f.hash + "@" + analyzer_version;  // facts of another analyzer are not reused
      auto it = facts_cache_.find(key);
      if (it == facts_cache_.end() || opts.full) {
        auto text = core::read_file(root_ / f.path);
        if (!text) continue;
        auto ff = opts.analyzer->analyze(f, *text);
        facts_cache_[key] = ff;
        new_facts.emplace_back(key, ff);
        ++stats.analyzed;
        it = facts_cache_.find(key);
      }
      facts.facts[f.path] = it->second;
    }
  }
  facts.files = files;
  for (const auto& b : schema->blocks) {
    if (b.has_code()) facts.api_hash[b.id] = block_api_hash(files, b.id);
  }

  // Checks: KSL (E/W/S) + drift (D).
  auto issues = core::check_schema(*schema);
  CheckOutput check_out;
  if (opts.analyzer != nullptr) check_out = opts.analyzer->check(*schema, facts);
  issues.insert(issues.end(), check_out.issues.begin(), check_out.issues.end());

  if (auto r = db_.begin(); !r) return std::unexpected(r.error());
  auto fail_tx = [&](const kk::Error& e) -> kk::Result<UpdateStats> {
    db_.rollback();
    return std::unexpected(e);
  };
  for (const char* t : {"DELETE FROM blocks", "DELETE FROM ports", "DELETE FROM links", "DELETE FROM invariants",
                        "DELETE FROM history", "DELETE FROM files", "DELETE FROM symbols", "DELETE FROM code_refs",
                        "DELETE FROM drift", "DELETE FROM search", "DELETE FROM tickets", "DELETE FROM probes",
                        "DELETE FROM test_results"}) {
    if (auto r = db_.exec(t); !r) return fail_tx(r.error());
  }
  for (const auto& [h, ff] : new_facts) {
    auto s = db_.q("INSERT OR REPLACE INTO facts(hash, json) VALUES(?, ?)");
    s.bind(1, h).bind(2, facts_to_json(ff).dump());
    if (auto r = s.run(); !r) return fail_tx(r.error());
  }

  std::set<std::string> drift_blocks;
  for (const auto& i : issues) {
    if (i.severity == 'E') drift_blocks.insert(i.block);
  }

  auto now = core::unix_now();
  auto ins_block = db_.q(
      "INSERT INTO blocks(id, parent, kind, purpose, thread, est, depth, dir, card_hash, api_hash, api_frozen_hash, "
      "status, updated_at) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)");
  auto ins_port = db_.q("INSERT OR IGNORE INTO ports(block, name, dir, type, signature, line) VALUES(?,?,?,?,?,?)");
  auto ins_inv = db_.q("INSERT OR REPLACE INTO invariants(block, idx, text) VALUES(?,?,?)");
  auto ins_hist = db_.q("INSERT INTO history(block, ticket, summary, ts) VALUES(?,?,?,?)");
  auto ins_search = db_.q("INSERT INTO search(block, purpose, inv, hist, body) VALUES(?,?,?,?,?)");
  std::map<std::string, std::vector<const CodeFile*>> by_block;
  for (const auto& f : files) by_block[f.block].push_back(&f);
  const auto links = schema->links();  // once for every block below (ADR 0028)
  for (const auto& b : schema->blocks) {
    std::string api_h = b.has_code() ? facts.api_hash[b.id] : "";
    std::string frozen;
    if (auto it = state->frozen_api.find(b.id); it != state->frozen_api.end()) frozen = it->second;
    auto code_h = block_test_hash(links, files, b.id);
    bool listed_exist = false;
    if (b.external()) {
      const auto list = b.file_list();
      std::error_code fec;
      listed_exist = !list.empty() && std::all_of(list.begin(), list.end(), [&](const std::string& f) {
        return fs::is_regular_file(schema->root / f, fec);
      });
    }
    auto status = b.has_code() ? compute_status(b, by_block[b.id], *state, drift_blocks.contains(b.id), api_h, code_h, listed_exist)
                               : (drift_blocks.contains(b.id) ? core::BlockStatus::Drift : core::BlockStatus::Design);
    ins_block.bind(1, b.id)
        .bind_opt(2, b.parent)
        .bind(3, b.kind ? std::string(core::to_string(*b.kind)) : std::string("?"))
        .bind(4, b.purpose.value)
        .bind_opt(5, b.thread.value)
        .bind_opt(6, b.est.value)
        .bind(7, b.depth)
        .bind(8, b.dir)
        .bind(9, file_fingerprint(root_ / b.dir / "block.ksl"))
        .bind_opt(10, api_h)
        .bind_opt(11, frozen)
        .bind(12, core::to_string(status))
        .bind(13, now);
    if (auto r = ins_block.run(); !r) return fail_tx(r.error());
    for (const auto& p : b.ports) {
      ins_port.bind(1, b.id).bind(2, p.name).bind(3, core::to_string(p.dir));
      if (p.dir == core::PortDir::Fn) {
        ins_port.bind_opt(4, p.ret).bind(5, p.signature());
      } else {
        ins_port.bind(4, p.type).bind(5, p.signature());
      }
      ins_port.bind(6, p.line);
      if (auto r = ins_port.run(); !r) return fail_tx(r.error());
    }
    std::vector<std::string> invs;
    for (std::size_t i = 0; i < b.invs.size(); ++i) {
      ins_inv.bind(1, b.id).bind(2, static_cast<int>(i)).bind(3, b.invs[i].text);
      if (auto r = ins_inv.run(); !r) return fail_tx(r.error());
      invs.push_back(b.invs[i].text);
    }
    std::vector<std::string> hist;
    for (std::size_t i = 0; i < b.hist.size(); ++i) {
      ins_hist.bind(1, b.id).bind(2, b.hist[i].ticket).bind(3, b.hist[i].text).bind(4, static_cast<int>(i));
      if (auto r = ins_hist.run(); !r) return fail_tx(r.error());
      hist.push_back(b.hist[i].ticket + " " + b.hist[i].text);
    }
    std::string body;
    if (core::is_notes_project(schema->project)) {
      if (auto nf = core::note_file(b); !nf.empty()) body = core::read_file(root_ / nf).value_or("");
    }
    ins_search.bind(1, b.id).bind(2, b.purpose.value).bind(3, core::join(invs, "; ")).bind(4, core::join(hist, "; ")).bind(5, body);
    if (auto r = ins_search.run(); !r) return fail_tx(r.error());
  }

  auto ins_link = db_.q(
      "INSERT INTO links(src_block, src_port, dst_block, dst_port, kind, via, sync, rate, thread_src, thread_dst, "
      "declared_in, line) VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
  for (const auto& l : schema->links()) {
    ins_link.bind(1, l.src_block)
        .bind_opt(2, l.src_port)
        .bind(3, l.dst_block)
        .bind_opt(4, l.dst_port)
        .bind(5, core::to_string(l.kind))
        .bind_opt(6, l.via)
        .bind_opt(7, l.sync)
        .bind_opt(8, l.rate)
        .bind_opt(9, l.thread_src)
        .bind_opt(10, l.thread_dst)
        .bind(11, l.declared_in)
        .bind(12, l.line);
    if (auto r = ins_link.run(); !r) return fail_tx(r.error());
  }

  auto ins_file = db_.q("INSERT OR REPLACE INTO files(path, block, role, hash, lines) VALUES(?,?,?,?,?)");
  auto ins_sym = db_.q("INSERT INTO symbols(file, block, name, kind, line, exported) VALUES(?,?,?,?,?,?)");
  for (const auto& f : files) {
    ins_file.bind(1, f.path).bind_opt(2, f.block).bind(3, f.role).bind(4, f.hash).bind(5, f.lines);
    if (auto r = ins_file.run(); !r) return fail_tx(r.error());
    auto it = facts.facts.find(f.path);
    if (it == facts.facts.end()) continue;
    for (const auto& s : it->second.symbols) {
      ins_sym.bind(1, f.path).bind_opt(2, f.block).bind(3, s.name).bind(4, s.kind).bind(5, s.line).bind(6, s.exported ? 1 : 0);
      if (auto r = ins_sym.run(); !r) return fail_tx(r.error());
    }
  }
  auto ins_ref = db_.q("INSERT INTO code_refs(from_block, from_file, line, to_block, to_role, kind) VALUES(?,?,?,?,?,?)");
  for (const auto& r : check_out.refs) {
    ins_ref.bind_opt(1, r.from_block).bind(2, r.from_file).bind(3, r.line).bind_opt(4, r.to_block).bind_opt(5, r.to_role).bind(6, r.kind);
    if (auto rr = ins_ref.run(); !rr) return fail_tx(rr.error());
  }
  auto ins_drift = db_.q("INSERT INTO drift(block, code, severity, message, file, line, col) VALUES(?,?,?,?,?,?,?)");
  for (const auto& i : issues) {
    ins_drift.bind_opt(1, i.block).bind(2, i.code).bind(3, std::string(1, i.severity)).bind(4, i.message)
        .bind_opt(5, i.loc.file).bind(6, i.loc.line).bind(7, i.loc.col);
    if (auto r = ins_drift.run(); !r) return fail_tx(r.error());
  }
  auto ins_test = db_.q(
      "INSERT OR REPLACE INTO test_results(block, contract_pass, contract_total, unit_pass, unit_total, "
      "integration_pass, integration_total, build_failed, fresh, failures, ts) VALUES(?,?,?,?,?,?,?,?,?,?,?)");
  const auto test_links = schema->links();
  for (const auto& [id, t] : state->tests) {
    bool fresh = t.code_hash == block_test_hash(test_links, files, id);
    ins_test.bind(1, id).bind(2, t.contract.pass).bind(3, t.contract.total).bind(4, t.unit.pass)
        .bind(5, t.unit.total).bind(6, t.integration.pass).bind(7, t.integration.total)
        .bind(8, t.build_failed ? 1 : 0).bind(9, fresh ? 1 : 0).bind(10, core::join(t.failures, "\n")).bind(11, t.ts);
    if (auto r = ins_test.run(); !r) return fail_tx(r.error());
  }

  if (auto r = refresh_service(); !r) return fail_tx(r.error());

  // Meta: project, idea, view order.
  {
    json order = json::object();
    const auto flow = schema->leaf_flow_order();  // once for every group (ADR 0028)
    std::vector<std::string> top;
    for (const auto* b : schema->ordered_children("", flow)) top.push_back(b->id);
    order[""] = top;
    for (const auto& b : schema->blocks) {
      if (b.children.empty()) continue;
      std::vector<std::string> kids;
      for (const auto* c : schema->ordered_children(b.id, flow)) kids.push_back(c->id);
      order[b.id] = kids;
    }
    auto set = db_.q("INSERT OR REPLACE INTO meta(key, value) VALUES(?, ?)");
    for (const auto& [k, v] : std::vector<std::pair<std::string, std::string>>{
             {"project", schema->project.name},
             {"idea", schema->project.idea.value},
             {"order", order.dump()},
             {"fingerprint", fingerprint},
             {"service_fingerprint", service_fingerprint},
             {"updated_at", std::to_string(now)}}) {
      set.bind(1, k).bind(2, v);
      if (auto r = set.run(); !r) return fail_tx(r.error());
    }
  }
  if (auto r = db_.commit(); !r) return fail_tx(r.error());
  last_fingerprint_ = fingerprint;
  last_service_fingerprint_ = service_fingerprint;
  stats.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  spdlog::debug("index: {} blocks, {} files, {} analyzed, {:.1f} ms", stats.blocks, stats.files, stats.analyzed, stats.ms);
  return stats;
}

void Index::load_facts_cache() {
  if (facts_loaded_) return;
  auto s = db_.q("SELECT hash, json FROM facts");
  while (s.step()) {
    try {
      facts_cache_[s.text(0)] = facts_from_json(json::parse(s.text(1)));
    } catch (const json::exception&) {
    }
  }
  facts_loaded_ = true;
}

IndexFacts Index::cached_facts(const std::vector<CodeFile>& files, ICodeAnalyzer* analyzer) {
  IndexFacts facts;
  facts.files = files;
  if (analyzer == nullptr) return facts;
  load_facts_cache();
  const std::string version = analyzer->version();
  for (const auto& f : files) {
    if (auto it = facts_cache_.find(f.hash + "@" + version); it != facts_cache_.end()) {
      facts.facts[f.path] = it->second;
    } else if (auto text = core::read_file(root_ / f.path)) {
      facts.facts[f.path] = analyzer->analyze(f, *text);
    }
  }
  return facts;
}

kk::VoidResult Index::insert_run(const RunRow& r) {
  auto s = db_.q(
      "INSERT OR IGNORE INTO runs(ticket, role, block, provider, model, tier, attempt, input_tokens, output_tokens, "
      "cache_write_tokens, cache_read_tokens, cost_usd, duration_ms, steps, outcome, ts, journal, cache_write_1h_tokens, "
      "session_cost) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
  s.bind_opt(1, r.ticket).bind(2, r.role).bind_opt(3, r.block).bind(4, r.provider).bind(5, r.model).bind(6, r.tier)
      .bind(7, r.attempt).bind(8, r.input_tokens).bind(9, r.output_tokens).bind(10, r.cache_write_tokens)
      .bind(11, r.cache_read_tokens).bind(12, r.cost_usd).bind(13, r.duration_ms).bind(14, r.steps)
      .bind(15, r.outcome).bind(16, r.ts).bind_opt(17, r.journal).bind(18, r.cache_write_1h_tokens)
      .bind(19, static_cast<std::int64_t>(r.session_cost ? 1 : 0));
  return s.run();
}

std::vector<core::Issue> Index::issues() {
  std::vector<core::Issue> out;
  auto s = db_.q("SELECT block, code, severity, message, file, line, col FROM drift ORDER BY rowid");
  while (s.step()) {
    core::Issue i;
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

std::vector<RunRow> Index::runs(std::string_view since_ts) {
  std::vector<RunRow> out;
  auto s = db_.q(
      "SELECT id, ticket, role, block, provider, model, tier, attempt, input_tokens, output_tokens, "
      "cache_write_tokens, cache_read_tokens, cost_usd, duration_ms, steps, outcome, ts, journal, cache_write_1h_tokens, "
      "session_cost FROM runs WHERE ts >= ? ORDER BY ts, id");
  s.bind(1, static_cast<std::int64_t>(since_ts.empty() ? 0LL : std::stoll(std::string(since_ts))));
  while (s.step()) {
    RunRow r;
    r.id = s.i64(0);
    r.ticket = s.text(1);
    r.role = s.text(2);
    r.block = s.text(3);
    r.provider = s.text(4);
    r.model = s.text(5);
    r.tier = s.text(6);
    r.attempt = static_cast<int>(s.i64(7));
    r.input_tokens = s.i64(8);
    r.output_tokens = s.i64(9);
    r.cache_write_tokens = s.i64(10);
    r.cache_read_tokens = s.i64(11);
    r.cost_usd = s.f64(12);
    r.duration_ms = s.i64(13);
    r.steps = static_cast<int>(s.i64(14));
    r.outcome = s.text(15);
    r.ts = s.i64(16);
    r.journal = s.text(17);
    r.cache_write_1h_tokens = s.i64(18);
    r.session_cost = s.i64(19) == 1;
    out.push_back(std::move(r));
  }
  return out;
}

Snapshot Index::snapshot() {
  Snapshot snap;
  {
    auto s = db_.q("SELECT key, value FROM meta WHERE key IN ('project', 'idea', 'order')");
    json order;
    while (s.step()) {
      auto k = s.text(0);
      if (k == "project") snap.project = s.text(1);
      if (k == "idea") snap.idea = s.text(1);
      if (k == "order") {
        try {
          order = json::parse(s.text(1));
        } catch (const json::exception&) {
        }
      }
    }
    auto b = db_.q("SELECT id, parent, kind, purpose, thread, est, depth, dir, card_hash, api_hash, api_frozen_hash, "
                   "status FROM blocks ORDER BY id");
    while (b.step()) {
      BlockRow r;
      r.id = b.text(0);
      r.parent = b.text(1);
      r.kind = b.text(2);
      r.purpose = b.text(3);
      r.thread = b.text(4);
      r.est = b.text(5);
      r.depth = static_cast<int>(b.i64(6));
      r.dir = b.text(7);
      r.card_hash = b.text(8);
      r.api_hash = b.text(9);
      r.api_frozen_hash = b.text(10);
      r.status = b.text(11);
      if (order.is_object() && order.contains(r.id)) r.children = order[r.id].get<std::vector<std::string>>();
      snap.blocks.push_back(std::move(r));
    }
    if (order.is_object() && order.contains("")) snap.top_level = order[""].get<std::vector<std::string>>();
  }
  {
    auto s = db_.q("SELECT block, name, dir, type, signature, line FROM ports ORDER BY block, line");
    while (s.step()) {
      snap.ports.push_back(PortRow{s.text(0), s.text(1), s.text(2), s.text(3), s.text(4), static_cast<int>(s.i64(5))});
    }
  }
  {
    auto s = db_.q("SELECT id, src_block, src_port, dst_block, dst_port, kind, via, sync, rate, thread_src, "
                   "thread_dst, declared_in, line FROM links ORDER BY id");
    while (s.step()) {
      LinkRow l;
      l.id = s.i64(0);
      l.src_block = s.text(1);
      l.src_port = s.text(2);
      l.dst_block = s.text(3);
      l.dst_port = s.text(4);
      l.kind = s.text(5);
      l.via = s.text(6);
      l.sync = s.text(7);
      l.rate = s.text(8);
      l.thread_src = s.text(9);
      l.thread_dst = s.text(10);
      l.declared_in = s.text(11);
      l.line = static_cast<int>(s.i64(12));
      snap.links.push_back(std::move(l));
    }
  }
  {
    auto s = db_.q("SELECT block, text FROM invariants ORDER BY block, idx");
    while (s.step()) snap.invariants[s.text(0)].push_back(s.text(1));
    auto h = db_.q("SELECT block, ticket, summary FROM history ORDER BY block, ts");
    while (h.step()) snap.history[h.text(0)].emplace_back(h.text(1), h.text(2));
  }
  {
    auto s = db_.q("SELECT block, code, severity, message, file, line FROM drift ORDER BY file, line, code");
    while (s.step()) {
      snap.drift.push_back(DriftRow{s.text(0), s.text(1), s.text(2), s.text(3), s.text(4), static_cast<int>(s.i64(5))});
    }
  }
  {
    auto s = db_.q("SELECT id, kind, status, origin, current_block, title, created_at, closed_at FROM tickets ORDER BY id");
    while (s.step()) {
      snap.tickets.push_back(TicketRow{s.text(0), s.text(1), s.text(2), s.text(3), s.text(4), s.text(5), s.i64(6), s.i64(7)});
    }
  }
  {
    // Latest run per (link, metric).
    auto s = db_.q("SELECT link_id, link, metric, run, n, min, max, avg, last, ts FROM probes ORDER BY link, metric, ts, run");
    std::map<std::pair<std::string, std::string>, ProbeRow> latest;
    while (s.step()) {
      ProbeRow p;
      p.link_id = s.i64(0);
      p.link = s.text(1);
      p.metric = s.text(2);
      p.run = s.text(3);
      p.n = s.i64(4);
      p.min = s.f64(5);
      p.max = s.f64(6);
      p.avg = s.f64(7);
      p.last = s.f64(8);
      p.ts = s.i64(9);
      latest[{p.link, p.metric}] = p;
    }
    for (auto& [_, p] : latest) snap.probes.push_back(std::move(p));
  }
  {
    auto s = db_.q("SELECT block, contract_pass, contract_total, unit_pass, unit_total, integration_pass, "
                   "integration_total, build_failed, fresh, failures, ts FROM test_results ORDER BY block");
    while (s.step()) {
      TestRow t;
      t.block = s.text(0);
      t.contract = {static_cast<int>(s.i64(1)), static_cast<int>(s.i64(2))};
      t.unit = {static_cast<int>(s.i64(3)), static_cast<int>(s.i64(4))};
      t.integration = {static_cast<int>(s.i64(5)), static_cast<int>(s.i64(6))};
      t.build_failed = s.i64(7) != 0;
      t.fresh = s.i64(8) != 0;
      t.failures = core::split(s.text(9), '\n');
      t.ts = s.i64(10);
      snap.tests.push_back(std::move(t));
    }
  }
  // Own counters, then roll up into groups.
  std::map<std::string, int> impl_lines;
  {
    auto s = db_.q("SELECT block, SUM(lines) FROM files WHERE role='impl' GROUP BY block");
    while (s.step()) impl_lines[s.text(0)] = static_cast<int>(s.i64(1));
  }
  for (auto& b : snap.blocks) {
    if (const auto* t = snap.test(b.id); t != nullptr && t->fresh) {
      b.failed_tests = (t->contract.total - t->contract.pass) + (t->unit.total - t->unit.pass) +
                       (t->integration.total - t->integration.pass);
    }
    for (const auto& d : snap.drift) {
      if (d.block == b.id && d.severity == "E") ++b.drift_errors;
    }
    b.impl_lines = impl_lines[b.id];
  }
  if (std::any_of(snap.blocks.begin(), snap.blocks.end(), [](const BlockRow& b) { return b.status == "needs_review"; })) {
    if (auto st = StateStore(root_).load()) {
      for (auto& b : snap.blocks) {
        if (auto it = st->review.find(b.id); it != st->review.end()) b.review = it->second;
      }
    }
  }
  for (auto& g : snap.blocks) {
    if (g.kind != "group") continue;
    int worst = -1;
    for (const auto& d : snap.blocks) {
      if (d.id == g.id || !Snapshot::under(g.id, d.id)) continue;
      if (d.kind != "group") {
        g.failed_tests += d.failed_tests;
        g.drift_errors += d.drift_errors;
        auto st = core::parse_block_status(d.status).value_or(core::BlockStatus::Design);
        worst = std::max(worst, core::badness(st));
      }
    }
    auto own = core::parse_block_status(g.status).value_or(core::BlockStatus::Design);
    if (own == core::BlockStatus::Drift) worst = std::max(worst, core::badness(own));
    if (worst >= 0) {
      for (auto st : {core::BlockStatus::Passing, core::BlockStatus::Implemented, core::BlockStatus::TestsReady,
                      core::BlockStatus::ApiFrozen, core::BlockStatus::Design, core::BlockStatus::NeedsReview,
                      core::BlockStatus::Drift, core::BlockStatus::Failing}) {
        if (core::badness(st) == worst) g.status = std::string(core::to_string(st));
      }
    }
    // Integration tests of the group itself count for the group.
    if (const auto* t = snap.test(g.id); t != nullptr && t->fresh) {
      int f = t->integration.total - t->integration.pass;
      g.failed_tests += f;
      if (f > 0 || t->build_failed) g.status = "failing";
    }
  }
  return snap;
}

}  // namespace kk::index
