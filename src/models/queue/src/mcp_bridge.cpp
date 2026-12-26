#include "kk/models/mcp_bridge.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/models/turn_json.hpp"
#include "kk/models/types.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

McpBridgeProvider::McpBridgeProvider(fs::path queue_dir, int wait_s)
    : dir_(queue_dir), queue_(std::move(queue_dir)), wait_s_(std::max(1, wait_s)) {}

// The client's tokens of a turn, estimated from what the MCP server showed it and what it answered
// (.karkas/mcp/traffic/<run>.jsonl, ADR 0026) the way a Claude Code session spends them (docs/adr/0031):
// - everything new in its context is written to the prompt cache once, with a 1-hour TTL (2x the input
//   price): what this turn showed, the model's own output, and on the run's first turn the session's
//   base context (its system prompt and the two tools, ~2K tokens);
// - every request reads the context cached so far again (cache reads);
// - the output is the text of the answer (a written file is its text, with the JSON around it) and the thinking of a
//   turn: 260 tokens and 0.515 a character, fitted on 81 sessions of Claude Code with 1 to 9 turns and answers of 186 to
//   18,857 characters (docs/adr/0090: mean error 17%). It was five times the answer, fitted on short answers (ADR 0031):
//   a worker that wrote a file of 44,000 characters had "used" 63,000 tokens, and its run ended on its budget.
// The old estimate (shown and answered text at the full input price, no cache) was 3-5x below the
// sessions' own cost on Endless Sky (round 3: $0.19 against $1.08); this one is within 10-20% there
// (fitted on round 3 run 3, checked on round 2 runs 4 and 5 and round 3 run 1). The real cost of a
// session Karkas launched replaces it when the session ends (index: costs.jsonl).
Usage McpBridgeProvider::traffic_usage(const McpTurn& t) const {
  Usage u;
  auto stem = t.run.ends_with(".jsonl") ? t.run.substr(0, t.run.size() - 6) : t.run;
  auto text = base::read_file(dir_ / "traffic" / (stem + ".jsonl"));
  if (!text) return u;
  // The run's turns in order: characters shown and answered.
  std::vector<std::string> order;
  std::map<std::string, std::pair<std::int64_t, std::int64_t>> turns;
  for (const auto& line : base::split(*text, '\n')) {
    auto j = json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    auto id = j.value("turn", "");
    if (id.empty()) continue;
    if (!turns.contains(id)) order.push_back(id);
    auto& [shown, answer] = turns[id];
    if (j.contains("shown")) shown = j.value("shown", std::int64_t{0});
    if (j.contains("answer")) answer = j.value("answer", std::int64_t{0});
  }
  constexpr double kCharsPerToken = 3.5;
  constexpr double kBaseContext = 2000;  // the session's own system prompt and tools
  constexpr double kOutputPerTurn = 260;
  constexpr double kOutputPerChar = 0.515;
  double cached = 0;  // the context written to the cache by the turns before
  for (std::size_t i = 0; i < order.size(); ++i) {
    const auto& [shown, answer] = turns[order[i]];
    const double out = kOutputPerTurn + static_cast<double>(answer) * kOutputPerChar;
    const double base = i == 0 ? kBaseContext : 0;
    const double write = static_cast<double>(shown) / kCharsPerToken + out + base;
    if (order[i] == t.id) {
      u.output_tokens = static_cast<std::int64_t>(out);
      u.cache_write_tokens = static_cast<std::int64_t>(write);
      u.cache_write_1h_tokens = u.cache_write_tokens;
      u.cache_read_tokens = static_cast<std::int64_t>(cached + base);
      u.input_tokens = 20;  // the few uncached tokens a request sends
      break;
    }
    cached += write;
  }
  return u;
}

Result<Response> McpBridgeProvider::send(const Request& req) {
  ++seq_;
  auto meta = json::parse(req.meta_json.empty() ? "{}" : req.meta_json, nullptr, false);
  McpTurn t;
  t.run = base::json_str(meta, "journal");
  std::string stem = t.run.empty() ? fmt::format("run-{}", base::unix_now()) : t.run;
  if (stem.ends_with(".jsonl")) stem.resize(stem.size() - 6);
  t.id = fmt::format("{}-{:03d}", stem, seq_);
  t.ticket = base::json_str(meta, "ticket");
  t.role = base::json_str(meta, "role");
  t.block = base::json_str(meta, "block");
  t.tier = base::json_str(meta, "tier");
  t.model = req.model;
  t.subagent = base::json_str(meta, "subagent");
  t.client = base::json_str(meta, "client");
  t.effort = req.effort;
  t.seq = seq_;
  t.ts = base::unix_now();
  if (auto r = queue_.put(t, turn_request_json(req, t.id)); !r) return std::unexpected(r.error());
  spdlog::info("mcp: turn {} waits for the MCP client{} ({} {} {})", t.id, t.client.empty() ? "" : " " + t.client, t.role, t.block,
               t.tier);
  const auto asked = std::chrono::steady_clock::now();
  auto t0 = asked;
  int polls = 0;
  while (true) {
    // While no session can start (the usage limit, a quota), the wait does not count.
    if (++polls % 16 == 0 && queue_.paused_until(t.client) > base::unix_now()) t0 = std::chrono::steady_clock::now();
    if (auto a = queue_.response(t.id)) {
      queue_.remove(t.id);
      auto r = turn_response(*a, t.id, req.model);
      if (r) {
        r->usage = traffic_usage(t);
        r->held = std::chrono::duration_cast<std::chrono::milliseconds>(t0 - asked);
      }
      return r;
    }
    if (base::cancelled()) {
      queue_.remove(t.id);
      return kk::fail("cancelled", "stopped by the user");
    }
    if (auto why = queue_.failure(t.id)) {  // no client will answer it (ADR 0083)
      queue_.remove(t.id);
      return kk::fail("mcp", *why);
    }
    if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(wait_s_)) {
      queue_.remove(t.id);
      if (!t.client.empty()) {
        // A turn of a tier bound to one client (ADR 0056): only that client could take it.
        return kk::fail("mcp", fmt::format("{} did not answer turn {} (tier {}) in {} s: open it on this project and let it serve "
                                           "the turns (kk_agent_next / kk_agent_act), or give this level or block another AI "
                                           "(karkas-gui: Project -> AI)",
                                           mcp_client_name(t.client), t.id, t.tier, wait_s_));
      }
      return kk::fail("mcp", fmt::format("no MCP client answered turn {} in {} s. Agents run in mode \"mcp\": connect an MCP client "
                                         "(Antigravity, Cursor, VS Code, Codex, Gemini CLI, Claude Code...) to `karkas mcp` and let it "
                                         "serve the turns (kk_agent_next / kk_agent_act), or switch [agents] mode to \"api\"",
                                         t.id, wait_s_));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
  }
}

Result<std::int64_t> McpBridgeProvider::count_tokens(const Request& req) {
  std::int64_t n = 0;
  for (const auto& b : req.system) n += static_cast<std::int64_t>(base::estimate_tokens(b.text));
  for (const auto& m : req.messages) {
    for (const auto& b : m.content) n += static_cast<std::int64_t>(base::estimate_tokens(b.text) + base::estimate_tokens(b.input_json));
  }
  return n;
}

std::unique_ptr<IProvider> mcp_bridge(fs::path queue_dir, int wait_s) {
  return std::make_unique<McpBridgeProvider>(std::move(queue_dir), wait_s);
}

}  // namespace kk::models
