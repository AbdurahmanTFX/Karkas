#include "kk/analysis/index.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"

namespace kk::analysis {

VoidResult Index::insert_run(const RunRow& r) {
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

}  // namespace kk::analysis
