#pragma once
// The index as one value: what the views, the GUI and the agents read without a query each.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/project/state.hpp"

namespace kk::analysis {

// --- structured rows ------------------------------------------------------------------
struct PortRow {
  std::string block, name, dir, type, signature;
  int line = 0;
};

struct LinkRow {
  std::int64_t id = 0;
  std::string src_block, src_port, dst_block, dst_port, kind, via, sync, rate;
  std::string thread_src, thread_dst, declared_in;
  int line = 0;
};

struct BlockRow {
  std::string id, parent, kind, purpose, thread, est, dir, status;
  int depth = 0;
  std::string card_hash, api_hash, api_frozen_hash;
  std::vector<std::string> children;  // in view order
  int failed_tests = 0;   // failing test cases (own; subtree for groups)
  int drift_errors = 0;   // E-level drift issues (own; subtree for groups)
  int impl_lines = 0;
  std::string review;     // why it is needs_review
};

struct DriftRow {
  std::string block, code, severity, message, file;
  int line = 0;
  [[nodiscard]] std::string str() const;  // "drift E D02 stream.pump impl/pump.cpp:12 message"
};

struct TicketRow {
  std::string id, kind, status, origin, current_block, title;
  std::int64_t created_at = 0, closed_at = 0;
};

struct ProbeRow {
  std::int64_t link_id = 0;
  std::string link, metric, run;
  std::int64_t n = 0;
  double min = 0, max = 0, avg = 0, last = 0;
  std::int64_t ts = 0;
  [[nodiscard]] std::string anomaly() const;  // "min0", "nonzero" or ""
  [[nodiscard]] std::string str() const;      // "a->b fill min=0 avg=3810 max=8192 anomaly=min0"
};

struct RunRow {
  std::int64_t id = 0;
  std::string ticket, role, block, provider, model, tier;
  int attempt = 0;
  std::int64_t input_tokens = 0, output_tokens = 0, cache_write_tokens = 0, cache_read_tokens = 0;
  std::int64_t cache_write_1h_tokens = 0;  // part of cache_write_tokens written with a 1-hour TTL (2x the input price)
  double cost_usd = 0;
  // The tokens and cost are those of the session(s) Karkas launched for the run, at list prices
  // (.karkas/mcp/launch/costs.jsonl, docs/adr/0031), not the estimate from its turns. Tokens with a cost of 0: no price
  // is known (models::unpriced, docs/adr/0090).
  bool session_cost = false;
  std::int64_t duration_ms = 0;
  int steps = 0;
  std::string outcome;
  std::int64_t ts = 0;
  std::string journal;
};

struct TestRow {
  std::string block;
  project::TestCounts contract, unit, integration;
  bool build_failed = false;
  bool fresh = false;  // matches the current code
  std::vector<std::string> failures;
  std::int64_t ts = 0;  // when the tests ran
};

struct Snapshot {
  std::string project, idea;
  std::vector<BlockRow> blocks;  // sorted by id
  std::vector<PortRow> ports;
  std::vector<LinkRow> links;
  std::map<std::string, std::vector<std::string>> invariants;
  std::map<std::string, std::vector<std::pair<std::string, std::string>>> history;  // block → (ticket, text)
  std::vector<DriftRow> drift;
  std::vector<TicketRow> tickets;
  std::vector<ProbeRow> probes;
  std::vector<TestRow> tests;
  std::vector<std::string> top_level;  // view order

  [[nodiscard]] const BlockRow* block(std::string_view id) const;
  [[nodiscard]] std::vector<const PortRow*> ports_of(std::string_view id) const;
  [[nodiscard]] const PortRow* port(std::string_view block, std::string_view name) const;
  [[nodiscard]] const TestRow* test(std::string_view block) const;
  [[nodiscard]] std::vector<std::string> children_of(std::string_view id) const;  // "" = top level
  [[nodiscard]] static bool under(std::string_view ancestor, std::string_view id);
};

}  // namespace kk::analysis
