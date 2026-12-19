#include "tables.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <spdlog/spdlog.h>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/db.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::string file_fingerprint(const fs::path& p) {
  std::error_code ec;
  if (!fs::exists(p, ec)) return "-";
  auto text = base::read_file(p);
  return text ? base::xxh3_hex(*text) : "?";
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
  return base::combine_hashes(std::move(items));
}

namespace {

// The tokens and cost of the session(s) that served one run, summed over its rows of .karkas/mcp/launch/costs.jsonl (the
// launcher writes one row per session it started, docs/adr/0029/0031; a row without cost_usd: no known price, 0090).
struct SessionCost {
  std::int64_t input = 0, output = 0, cache_write = 0, cache_write_1h = 0, cache_read = 0;
  double usd = 0;
};

std::map<std::string, SessionCost> read_session_costs(const fs::path& file) {
  std::map<std::string, SessionCost> out;
  auto text = base::read_file(file);
  if (!text) return out;
  for (const auto& line : base::split(*text, '\n')) {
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

std::int64_t mtime_s(const fs::path& p) {
  std::error_code ec;
  auto t = fs::last_write_time(p, ec);
  if (ec) return 0;
  auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
  return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

VoidResult write_tickets(Db& db, const fs::path& root) {
  const auto karkas = project::karkas_dir(root);
  auto ins = db.q("INSERT OR REPLACE INTO tickets(id, kind, status, origin, current_block, created_at, closed_at, "
                   "title) VALUES(?,?,?,?,?,?,?,?)");
  std::error_code ec;
  std::vector<fs::path> tfiles;
  for (const auto& e : fs::directory_iterator(karkas / "tickets", ec)) {
    if (e.path().extension() == ".ksl") tfiles.push_back(e.path());
  }
  std::sort(tfiles.begin(), tfiles.end());
  for (const auto& p : tfiles) {
    auto text = base::read_file(p);
    if (!text) continue;
    auto t = project::parse_ticket_text(*text, base::rel_str(root, p));
    if (!t) {
      spdlog::warn("index: {}", t.error().str());
      continue;
    }
    std::string cur;
    for (const auto& e : t->trail) {
      if (e.type != project::TrailEntry::Type::Level) continue;
      cur = e.get("pick").empty() ? e.get("at") : e.get("pick");
    }
    auto mt = mtime_s(p);
    ins.bind(1, t->id).bind(2, t->kind.value).bind(3, t->status.value).bind(4, t->origin.value).bind_opt(5, cur)
        .bind(6, mt).bind(7, t->status.value == "closed" ? mt : 0)
        .bind(8, t->symptom.set ? t->symptom.value : t->task.value);
    if (auto r = ins.run(); !r) return std::unexpected(r.error());
  }
  return {};
}

// Raw JSONL of the probes folded into summaries (12.5).
VoidResult write_probes(Db& db, const fs::path& karkas) {
  std::map<std::pair<std::string, std::string>, std::int64_t> link_ids;
  {
    auto s = db.q("SELECT id, src_block, dst_block FROM links");
    while (s.step()) link_ids.emplace(std::make_pair(s.text(1), s.text(2)), s.i64(0));
  }
  auto ins = db.q("INSERT INTO probes(link_id, metric, n, min, max, avg, last, run, ts, link) VALUES(?,?,?,?,?,?,?,?,?,?)");
  std::error_code ec;
  std::vector<fs::path> pfiles;
  for (const auto& e : fs::directory_iterator(karkas / "probes", ec)) {
    if (e.path().extension() == ".jsonl") pfiles.push_back(e.path());
  }
  std::sort(pfiles.begin(), pfiles.end());
  for (const auto& p : pfiles) {
    auto text = base::read_file(p);
    if (!text) continue;
    struct Agg {
      std::int64_t n = 0;
      double min = 0, max = 0, sum = 0, last = 0;
    };
    std::map<std::pair<std::string, std::string>, Agg> agg;
    for (const auto& line : base::split(*text, '\n')) {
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
  return {};
}

// The journals that are not in the table yet (16.1). A run whose turns a Claude Code session
// launched by Karkas served gets that session's own tokens and cost when the session has ended
// (.karkas/mcp/launch/costs.jsonl; several rows when the run was started again, docs/adr/0031).
VoidResult add_runs(Index& index, const fs::path& karkas) {
  auto& db = index.db();
  const auto session_costs = read_session_costs(karkas / "mcp" / "launch" / "costs.jsonl");
  std::set<std::string> known;
  {
    auto s = db.q("SELECT journal FROM runs WHERE journal IS NOT NULL");
    while (s.step()) known.insert(s.text(0));
  }
  for (const auto& [journal, sc] : session_costs) {
    if (!known.contains(journal)) continue;
    auto u = db.q(
        "UPDATE runs SET input_tokens=?, output_tokens=?, cache_write_tokens=?, cache_write_1h_tokens=?, "
        "cache_read_tokens=?, cost_usd=?, session_cost=1 WHERE journal=? AND (session_cost IS NOT 1 OR cost_usd != ? OR output_tokens != ?)");
    u.bind(1, sc.input).bind(2, sc.output).bind(3, sc.cache_write).bind(4, sc.cache_write_1h).bind(5, sc.cache_read)
        .bind(6, sc.usd).bind(7, journal).bind(8, sc.usd).bind(9, sc.output);
    if (auto r = u.run(); !r) return std::unexpected(r.error());
  }
  std::error_code ec;
  std::vector<fs::path> jfiles;
  for (const auto& e : fs::directory_iterator(karkas / "runs", ec)) {
    if (e.is_regular_file(ec) && e.path().extension() == ".jsonl") jfiles.push_back(e.path());
  }
  std::sort(jfiles.begin(), jfiles.end());
  for (const auto& p : jfiles) {
    auto name = p.filename().string();
    if (known.contains(name)) continue;
    auto text = base::read_file(p);
    if (!text) continue;
    auto lines = base::split(*text, '\n');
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
        if (auto rr = index.insert_run(r); !rr) return std::unexpected(rr.error());
      } catch (const json::exception&) {
        continue;
      }
      break;
    }
  }
  return {};
}

}  // namespace

VoidResult tables::refresh_service(Index& index, const fs::path& root, const std::string& fingerprint) {
  auto& db = index.db();
  const auto karkas = project::karkas_dir(root);
  for (const char* t : {"DELETE FROM tickets", "DELETE FROM probes"}) {
    if (auto r = db.exec(t); !r) return std::unexpected(r.error());
  }
  if (auto r = write_tickets(db, root); !r) return r;
  if (auto r = write_probes(db, karkas); !r) return r;
  if (auto r = add_runs(index, karkas); !r) return r;
  auto set = db.q("INSERT OR REPLACE INTO meta(key, value) VALUES('service_fingerprint', ?)");
  set.bind(1, fingerprint);
  return set.run();
}

}  // namespace kk::analysis
