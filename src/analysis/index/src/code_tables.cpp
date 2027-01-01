#include "tables.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/db.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

project::BlockStatus compute_status(const project::Block& b, const std::vector<const CodeFile*>& files,
                                 const project::ProjectState& st, bool drift_error, const std::string& api_hash,
                                 const std::string& code_hash, bool listed_exist, const std::function<bool()>& header_alone) {
  using project::BlockStatus;
  if (b.box == project::Box::Closed) return BlockStatus::Foreign;
  if (drift_error) return project::BlockStatus::Drift;
  if (st.review.contains(b.id)) return project::BlockStatus::NeedsReview;
  if (auto it = st.tests.find(b.id); it != st.tests.end() && it->second.code_hash == code_hash) {
    const auto& r = it->second;
    if (r.build_failed || r.failed() > 0) return project::BlockStatus::Failing;
    if (r.total() > 0) return project::BlockStatus::Passing;
  }
  bool impl = false;
  bool contract = false;
  for (const auto* f : files) {
    if (f->role == "impl" && !f->skeleton) impl = true;
    if (f->role == "test" && f->path.find("/" + std::string("contract") + "/") != std::string::npos) contract = true;
  }
  if (impl || header_alone()) return project::BlockStatus::Implemented;
  // Imported code (header-only modules included): it exists, so it is implemented.
  if (b.external() && std::any_of(files.begin(), files.end(), [](const CodeFile* f) { return f->role == "api" && !f->skeleton; })) {
    return project::BlockStatus::Implemented;
  }
  // An imported block of data or configuration only (hypridle.conf, a dunstrc): its files exist.
  if (b.external() && files.empty() && listed_exist) return project::BlockStatus::Implemented;
  if (contract) return project::BlockStatus::TestsReady;
  auto fz = st.frozen_api.find(b.id);
  if (fz != st.frozen_api.end() && !api_hash.empty() && fz->second == api_hash) return project::BlockStatus::ApiFrozen;
  return project::BlockStatus::Design;
}

}  // namespace

namespace tables {

VoidResult clear(Db& db) {
  for (const char* t : {"DELETE FROM blocks", "DELETE FROM ports", "DELETE FROM links", "DELETE FROM invariants",
                        "DELETE FROM history", "DELETE FROM files", "DELETE FROM symbols", "DELETE FROM code_refs",
                        "DELETE FROM drift", "DELETE FROM search", "DELETE FROM tickets", "DELETE FROM probes",
                        "DELETE FROM test_results"}) {
    if (auto r = db.exec(t); !r) return std::unexpected(r.error());
  }
  return {};
}

VoidResult write_blocks(Db& db, const Contents& c) {
  auto now = base::unix_now();
  auto ins_block = db.q(
      "INSERT INTO blocks(id, parent, kind, purpose, thread, est, depth, dir, card_hash, api_hash, api_frozen_hash, "
      "status, updated_at) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)");
  auto ins_port = db.q("INSERT OR IGNORE INTO ports(block, name, dir, type, signature, line) VALUES(?,?,?,?,?,?)");
  auto ins_inv = db.q("INSERT OR REPLACE INTO invariants(block, idx, text) VALUES(?,?,?)");
  auto ins_hist = db.q("INSERT INTO history(block, ticket, summary, ts) VALUES(?,?,?,?)");
  auto ins_search = db.q("INSERT INTO search(block, purpose, inv, hist, body) VALUES(?,?,?,?,?)");
  std::set<std::string> drift_blocks;
  for (const auto& i : c.issues) {
    if (i.severity == 'E') drift_blocks.insert(i.block);
  }
  std::map<std::string, std::vector<const CodeFile*>> by_block;
  for (const auto& f : c.files) by_block[f.block].push_back(&f);
  for (const auto& b : c.schema.blocks) {
    std::string api_h = b.has_code() ? c.facts.api_hash.at(b.id) : "";
    std::string frozen;
    if (auto it = c.state.frozen_api.find(b.id); it != c.state.frozen_api.end()) frozen = it->second;
    auto code_h = block_test_hash(c.links, c.files, b.id);
    bool listed_exist = false;
    if (b.external()) {
      const auto list = b.file_list();
      std::error_code fec;
      listed_exist = !list.empty() && std::all_of(list.begin(), list.end(), [&](const std::string& f) {
        return fs::is_regular_file(c.schema.root / f, fec);
      });
    }
    auto status = b.has_code() ? compute_status(b, by_block[b.id], c.state, drift_blocks.contains(b.id), api_h, code_h, listed_exist,
                                                [&] { return !b.external() && whole_in_headers(c.schema, c.files, b.id); })
                               : (drift_blocks.contains(b.id) ? project::BlockStatus::Drift : project::BlockStatus::Design);
    ins_block.bind(1, b.id)
        .bind_opt(2, b.parent)
        .bind(3, b.kind ? std::string(project::to_string(*b.kind)) : std::string("?"))
        .bind(4, b.purpose.value)
        .bind_opt(5, b.thread.value)
        .bind_opt(6, b.est.value)
        .bind(7, b.depth)
        .bind(8, b.dir)
        .bind(9, file_fingerprint(c.schema.root / b.dir / "block.ksl"))
        .bind_opt(10, api_h)
        .bind_opt(11, frozen)
        .bind(12, project::to_string(status))
        .bind(13, now);
    if (auto r = ins_block.run(); !r) return std::unexpected(r.error());
    for (const auto& p : b.ports) {
      ins_port.bind(1, b.id).bind(2, p.name).bind(3, project::to_string(p.dir));
      if (p.dir == project::PortDir::Fn) {
        ins_port.bind_opt(4, p.ret).bind(5, p.signature());
      } else {
        ins_port.bind(4, p.type).bind(5, p.signature());
      }
      ins_port.bind(6, p.line);
      if (auto r = ins_port.run(); !r) return std::unexpected(r.error());
    }
    std::vector<std::string> invs;
    for (std::size_t i = 0; i < b.invs.size(); ++i) {
      ins_inv.bind(1, b.id).bind(2, static_cast<int>(i)).bind(3, b.invs[i].text);
      if (auto r = ins_inv.run(); !r) return std::unexpected(r.error());
      invs.push_back(b.invs[i].text);
    }
    std::vector<std::string> hist;
    for (std::size_t i = 0; i < b.hist.size(); ++i) {
      ins_hist.bind(1, b.id).bind(2, b.hist[i].ticket).bind(3, b.hist[i].text).bind(4, static_cast<int>(i));
      if (auto r = ins_hist.run(); !r) return std::unexpected(r.error());
      hist.push_back(b.hist[i].ticket + " " + b.hist[i].text);
    }
    std::string body;
    if (project::is_notes_project(c.schema.project)) {
      if (auto nf = project::note_file(b); !nf.empty()) body = base::read_file(c.schema.root / nf).value_or("");
    }
    ins_search.bind(1, b.id).bind(2, b.purpose.value).bind(3, base::join(invs, "; ")).bind(4, base::join(hist, "; ")).bind(5, body);
    if (auto r = ins_search.run(); !r) return std::unexpected(r.error());
  }
  return {};
}

VoidResult write_links(Db& db, const Contents& c) {
  auto ins_link = db.q(
      "INSERT INTO links(src_block, src_port, dst_block, dst_port, kind, via, sync, rate, thread_src, thread_dst, "
      "declared_in, line) VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
  for (const auto& l : c.links) {
    ins_link.bind(1, l.src_block)
        .bind_opt(2, l.src_port)
        .bind(3, l.dst_block)
        .bind_opt(4, l.dst_port)
        .bind(5, project::to_string(l.kind))
        .bind_opt(6, l.via)
        .bind_opt(7, l.sync)
        .bind_opt(8, l.rate)
        .bind_opt(9, l.thread_src)
        .bind_opt(10, l.thread_dst)
        .bind(11, l.declared_in)
        .bind(12, l.line);
    if (auto r = ins_link.run(); !r) return std::unexpected(r.error());
  }
  return {};
}

VoidResult write_code(Db& db, const Contents& c) {
  auto ins_file = db.q("INSERT OR REPLACE INTO files(path, block, role, hash, lines) VALUES(?,?,?,?,?)");
  auto ins_sym = db.q("INSERT INTO symbols(file, block, name, kind, line, exported) VALUES(?,?,?,?,?,?)");
  for (const auto& f : c.files) {
    ins_file.bind(1, f.path).bind_opt(2, f.block).bind(3, f.role).bind(4, f.hash).bind(5, f.lines);
    if (auto r = ins_file.run(); !r) return std::unexpected(r.error());
    auto it = c.facts.facts.find(f.path);
    if (it == c.facts.facts.end()) continue;
    for (const auto& s : it->second.symbols) {
      ins_sym.bind(1, f.path).bind_opt(2, f.block).bind(3, s.name).bind(4, s.kind).bind(5, s.line).bind(6, s.exported ? 1 : 0);
      if (auto r = ins_sym.run(); !r) return std::unexpected(r.error());
    }
  }
  auto ins_ref = db.q("INSERT INTO code_refs(from_block, from_file, line, to_block, to_role, kind) VALUES(?,?,?,?,?,?)");
  for (const auto& r : c.refs) {
    ins_ref.bind_opt(1, r.from_block).bind(2, r.from_file).bind(3, r.line).bind_opt(4, r.to_block).bind_opt(5, r.to_role).bind(6, r.kind);
    if (auto rr = ins_ref.run(); !rr) return std::unexpected(rr.error());
  }
  return {};
}

VoidResult write_issues(Db& db, const Contents& c) {
  auto ins_drift = db.q("INSERT INTO drift(block, code, severity, message, file, line, col) VALUES(?,?,?,?,?,?,?)");
  for (const auto& i : c.issues) {
    ins_drift.bind_opt(1, i.block).bind(2, i.code).bind(3, std::string(1, i.severity)).bind(4, i.message)
        .bind_opt(5, i.loc.file).bind(6, i.loc.line).bind(7, i.loc.col);
    if (auto r = ins_drift.run(); !r) return std::unexpected(r.error());
  }
  return {};
}

VoidResult write_tests(Db& db, const Contents& c) {
  auto ins_test = db.q(
      "INSERT OR REPLACE INTO test_results(block, contract_pass, contract_total, unit_pass, unit_total, "
      "integration_pass, integration_total, build_failed, fresh, failures, ts) VALUES(?,?,?,?,?,?,?,?,?,?,?)");
  for (const auto& [id, t] : c.state.tests) {
    bool fresh = t.code_hash == block_test_hash(c.links, c.files, id);
    ins_test.bind(1, id).bind(2, t.contract.pass).bind(3, t.contract.total).bind(4, t.unit.pass)
        .bind(5, t.unit.total).bind(6, t.integration.pass).bind(7, t.integration.total)
        .bind(8, t.build_failed ? 1 : 0).bind(9, fresh ? 1 : 0).bind(10, base::join(t.failures, "\n")).bind(11, t.ts);
    if (auto r = ins_test.run(); !r) return std::unexpected(r.error());
  }
  return {};
}

VoidResult write_meta(Db& db, const Contents& c, std::vector<std::pair<std::string, std::string>> values) {
  json order = json::object();
  const auto flow = c.schema.leaf_flow_order();  // once for every group (ADR 0028)
  std::vector<std::string> top;
  for (const auto* b : c.schema.ordered_children("", flow)) top.push_back(b->id);
  order[""] = top;
  for (const auto& b : c.schema.blocks) {
    if (b.children.empty()) continue;
    std::vector<std::string> kids;
    for (const auto* kid : c.schema.ordered_children(b.id, flow)) kids.push_back(kid->id);
    order[b.id] = kids;
  }
  values.emplace_back("project", c.schema.project.name);
  values.emplace_back("idea", c.schema.project.idea.value);
  values.emplace_back("order", base::dump_json(order));
  values.emplace_back("updated_at", std::to_string(base::unix_now()));
  auto set = db.q("INSERT OR REPLACE INTO meta(key, value) VALUES(?, ?)");
  for (const auto& [k, v] : values) {
    set.bind(1, k).bind(2, v);
    if (auto r = set.run(); !r) return std::unexpected(r.error());
  }
  return {};
}

}  // namespace tables

}  // namespace kk::analysis
