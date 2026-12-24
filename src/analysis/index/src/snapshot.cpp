#include "kk/analysis/index.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

using json = nlohmann::json;

std::string DriftRow::str() const {
  std::string loc = file;
  if (line > 0) loc += fmt::format(":{}", line);
  return fmt::format("drift {} {} {}{}{}", severity, code, block.empty() ? "-" : block,
                     loc.empty() ? "" : " " + loc, " " + message);
}

std::string ProbeRow::anomaly() const {
  auto m = base::to_lower(metric);
  if (base::contains(m, "fill") && n > 0 && min <= 0.0 && max > 0.0) return "min0";
  if ((base::contains(m, "drop") || base::contains(m, "overrun") || base::contains(m, "underrun") ||
       base::contains(m, "error")) &&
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

bool Snapshot::under(std::string_view ancestor, std::string_view id) { return project::Schema::is_under(ancestor, id); }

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
      t.failures = base::split(s.text(9), '\n');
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
    if (auto st = project::StateStore(root_).load()) {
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
        auto st = project::parse_block_status(d.status).value_or(project::BlockStatus::Design);
        worst = std::max(worst, project::badness(st));
      }
    }
    auto own = project::parse_block_status(g.status).value_or(project::BlockStatus::Design);
    if (own == project::BlockStatus::Drift) worst = std::max(worst, project::badness(own));
    if (worst >= 0) {
      for (auto st : {project::BlockStatus::Passing, project::BlockStatus::Implemented, project::BlockStatus::TestsReady,
                      project::BlockStatus::ApiFrozen, project::BlockStatus::Design, project::BlockStatus::NeedsReview,
                      project::BlockStatus::Drift, project::BlockStatus::Failing}) {
        if (project::badness(st) == worst) g.status = std::string(project::to_string(st));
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

}  // namespace kk::analysis
