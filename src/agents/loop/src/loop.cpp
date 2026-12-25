#include "kk/agents/loop.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <optional>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/launcher.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/presets.hpp"
#include "kk/models/provider.hpp"
#include "kk/models/tokens.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"

namespace kk::agents {

using json = nlohmann::json;

const project::ModelTier* tier_config(const project::Config& cfg, const std::string& tier) { return cfg.tier(tier); }

AgentRunner::AgentRunner(fs::path project_root, const project::Config& cfg, ProviderFactory providers, analysis::Index* idx)
    : root_(std::move(project_root)), cfg_(cfg), providers_(std::move(providers)), idx_(idx) {}

namespace {

models::Tokens tokens_of(const models::Usage& u) {
  return models::Tokens{u.input_tokens, u.output_tokens, u.cache_write_tokens - u.cache_write_1h_tokens,
                         u.cache_write_1h_tokens, u.cache_read_tokens};
}

// Journal payloads carry model output and file contents: invalid UTF-8 becomes U+FFFD
// instead of an exception that would abort the run.
std::string clip(const std::string& s, std::size_t n) { return base::truncate_utf8(s, n) + (s.size() <= n ? "" : "..."); }

std::string role_name_of(const AgentSpec& spec) { return spec.role_name.empty() ? std::string(to_string(spec.role)) : spec.role_name; }

// The messages a run begins with: the stable context, what was said before the task (docs/adr/0098), the task. The sides take turns, so
// neighbours of one side are one message.
std::vector<models::Message> opening(const AgentSpec& spec) {
  std::vector<models::Message> out;
  auto add = [&](bool human, const std::string& text, bool cache = false) {
    if (out.empty() && !human) out.push_back({"user", {models::ContentBlock::make_text("(The conversation goes on.)")}});  // an API wants the human first
    const std::string role = human ? "user" : "assistant";
    if (out.empty() || out.back().role != role) out.push_back({role, {}});
    out.back().content.push_back(models::ContentBlock::make_text(text, cache));
  };
  if (!spec.context_text.empty()) add(true, spec.context_text, true);
  bool said = false;
  for (const auto& s : spec.history) {
    if (base::trim(s.text).empty()) continue;
    add(s.human, s.text);
    said = true;
  }
  if (said) out.back().content.back().cache = true;
  add(true, spec.task_text.empty() ? "Begin." : spec.task_text);
  return out;
}

// The first request of a run. Prefix order for the cache (9.6): tools → system (marker) → stable context (marker) → conversation (marker)
// → task; the last marker moves forward with every step.
models::Request first_request(const project::Config& cfg, const AgentSpec& spec, const project::ModelTier& tier, const IToolHost& host,
                              const std::string& journal) {
  models::Request req;
  // The model the client of an MCP tier is asked to run ("" = its own choice; a display name is no model).
  req.model = tier.is_mcp() ? models::mcp_tier_model(tier) : tier.model;
  req.max_tokens = cfg.max_output_tokens;
  if ((spec.role == Role::Orchestrator || spec.role == Role::Navigator) && cfg.max_output_tokens_routing > 0) {
    req.max_tokens = req.max_tokens > 0 ? std::min(req.max_tokens, cfg.max_output_tokens_routing) : cfg.max_output_tokens_routing;
  }
  req.cache_ttl = cfg.cache_ttl;
  // [effort] per role beats the tier's effort: a dispatch decision rarely needs deep reasoning.
  const std::string role_name = role_name_of(spec);
  if (auto e = cfg.role_effort.find(role_name); e != cfg.role_effort.end()) {
    req.effort = e->second;
  } else {
    req.effort = tier.effort;
  }
  if (tier.provider == "anthropic" &&
      (tier.fallbacks == "default" || (tier.fallbacks == "auto" && models::supports_default_fallback(tier.model)))) {
    req.fallbacks = "default";
  }
  const auto tools = host.tools();
  for (const auto& t : tools) req.tools.push_back({t.name, t.description, t.schema_json, false});
  if (tier.by_schema() && tools.size() == 1) req.answer_schema_json = tools[0].narrow_json.empty() ? tools[0].schema_json : tools[0].narrow_json;
  req.system = {models::ContentBlock::make_text(spec.system_text, true)};
  req.messages = opening(spec);
  req.converses = spec.converses;
  // Which run the turns belong to (the MCP bridge shows it to the client; APIs ignore it).
  // Subagent name is attached when the tier is a Claude model (or [agents] client = "claude"): only those
  // tiers have a generated karkas-<tier> subagent. An MCP tier names its client instead (ADR 0056).
  const std::string subagent = (!tier.claude_model().empty() || (!tier.is_mcp() && cfg.mcp_claude_only()))
                                   ? project::subagent_name(spec.tier)
                                   : std::string();
  req.meta_json = base::dump_json(json{{"journal", journal},
                       {"ticket", spec.ticket},
                       {"role", role_name},
                       {"block", spec.block.empty() ? "root" : spec.block},
                       {"tier", spec.tier},
                       {"subagent", subagent},
                       // Only that client's `karkas mcp` takes the turns of a tier bound to it (ADR 0056).
                       {"client", tier.bound_client()},
                       {"attempt", spec.attempt}});
  return req;
}

// What the model sent, as the journal keeps it.
json content_json(const models::Response& resp) {
  json content = json::array();
  for (const auto& b : resp.content) {
    if (!b.raw_json.empty()) {
      try {
        content.push_back(json::parse(b.raw_json));
        continue;
      } catch (const json::exception&) {
      }
    }
    if (b.type == models::ContentBlock::Type::Text) content.push_back({{"type", "text"}, {"text", b.text}});
    if (b.type == models::ContentBlock::Type::ToolUse) {
      content.push_back({{"type", "tool_use"}, {"id", b.id}, {"name", b.name}, {"input", json::parse(b.input_json, nullptr, false)}});
    }
  }
  return content;
}

// The turns of one run: the request grows by an answer and its tool results per step, until a tool ends the run or a
// limit does.
class Turns {
 public:
  Turns(const AgentSpec& spec, IToolHost& host, const project::ModelTier& tier, models::RunJournal& journal, AgentResult& res,
        std::function<bool()> stop_now)
      : spec_(spec), host_(host), tier_(tier), journal_(journal), res_(res), stop_now_(std::move(stop_now)) {}

  void run(models::IProvider& provider, models::Request& req, std::chrono::steady_clock::time_point& t0) {
    while (true) {
      if (!within_limits(t0)) break;
      auto resp = provider.send(req);
      ++res_.steps;
      if (!resp && (resp.error().code == "cancelled" || stop_now_())) {
        cancelled();
        break;
      }
      if (!resp) {
        res_.outcome = "error";
        res_.error = resp.error().message;
        (void)journal_.step("error", base::dump_json(json{{"message", res_.error}}));
        break;
      }
      t0 += resp->held;  // waiting for a quota is no work of the run (docs/adr/0085)
      res_.tokens += tokens_of(resp->usage);
      (void)journal_.step("response", base::dump_json(json{{"stop_reason", resp->stop_reason},
                                            {"usage",
                                             {{"input", resp->usage.input_tokens},
                                              {"output", resp->usage.output_tokens},
                                              {"reasoning", resp->usage.reasoning_tokens},
                                              {"cache_write", resp->usage.cache_write_tokens},
                                              {"cache_read", resp->usage.cache_read_tokens}}},
                                            {"content", content_json(*resp)}}));
      auto text = resp->text();
      if (!text.empty()) res_.final_text = text;
      req.messages.push_back({"assistant", resp->content});
      // The budget follows what tokens cost: a cache read is 10-30x cheaper than input and every
      // step re-reads the whole prefix, so counting it fully stopped cheap 20-step runs midway
      // (a DeepSeek worker: 16k in, 14k out, 283k cache reads, $0.02, ADR 0021).
      long long used = res_.tokens.input + res_.tokens.output + res_.tokens.cache_write() + res_.tokens.cache_read / 10;
      if (resp->stop_reason == "refusal") {
        res_.outcome = "refusal";
        break;
      }
      auto uses = resp->tool_uses();
      if (uses.empty()) {
        if (spec_.converses && !base::trim(text).empty()) {
          res_.outcome = "answer";
          break;
        }
        if (auto say = nudge(*resp)) {
          req.messages.push_back({"user", {models::ContentBlock::make_text(*say, true)}});
          continue;
        }
        res_.outcome = "end_turn";
        break;
      }
      empty_answers_ = 0;
      if (!base::trim(text).empty()) host_.said(text);
      models::Message results{"user", {}};
      const bool ended = call_tools(uses, results);
      t0 += std::exchange(held_, {});  // nor is the work of others
      if (ended) {
        res_.outcome = "terminal";
        break;
      }
      // Who talks with a human owes them an answer: its budget used up, it gives one with what it knows (docs/adr/0098).
      const bool spent = spec_.max_tokens > 0 && used > spec_.max_tokens;
      if (spent && (!spec_.converses || std::exchange(wrapping_up_, true))) {
        res_.outcome = "budget";
        break;
      }
      // Move the cache marker to the newest stable block: the latest tool results.
      if (!results.content.empty()) results.content.back().cache = true;
      // The next answer is the last one: said, so the agent decides on what it has read instead of reading on to the
      // limit and ending with no result (ADR 0083: an orchestrator read cards for all its 8 steps).
      if (spent || res_.steps + 1 == spec_.max_steps) {
        results.content.push_back(models::ContentBlock::make_text(
            spec_.converses ? "This is your last step: answer the human now, in words, with what you know. Say what is done and what is left."
                            : "This is your last step. End it with the tool that finishes your work (dispatch, report, answer or escalate, "
                              "the one your role has), deciding on what you have read: another read ends the run without a result.",
            false));
      }
      req.messages.push_back(std::move(results));
    }
  }

 private:
  void cancelled() {
    res_.outcome = "cancelled";
    (void)journal_.step("cancelled", base::dump_json(json{{"message", "stopped by the user"}}));
  }

  // A stop, the steps or the time of the run used up: the outcome is set and false returned.
  bool within_limits(std::chrono::steady_clock::time_point t0) {
    if (stop_now_()) {
      cancelled();
      return false;
    }
    if (res_.steps >= spec_.max_steps) {
      res_.outcome = "max_steps";
      return false;
    }
    if (std::chrono::steady_clock::now() - t0 > spec_.timeout) {
      res_.outcome = "timeout";
      return false;
    }
    return true;
  }

  // An answer without a tool call: what the agent is told before it answers again, none when the run ends.
  std::optional<std::string> nudge(const models::Response& resp) {
    // Cut at the output limit while thinking: the API drops the hidden reasoning, so the
    // model would start over. Its last thoughts come back as text with a "decide now"
    // (seen with DeepSeek: 8192 reasoning tokens, then a fresh 8192).
    if (resp.stop_reason == "max_tokens" && cuts_ < 3 && res_.steps < spec_.max_steps) {
      ++cuts_;
      std::string thought;
      for (const auto& b : resp.content) {
        if (b.type == models::ContentBlock::Type::Other && !b.text.empty()) thought = b.text;
      }
      std::string tail = thought.size() > 2000 ? "..." + base::truncate_utf8(thought.substr(thought.size() - 2000), 2000) : thought;
      std::string msg = spec_.converses ? "Your answer was cut at the output limit before its first word." : "Your answer was cut at the output limit before any tool call.";
      if (!tail.empty()) msg += " Your last thoughts were:\n<<<\n" + tail + "\n>>>\nContinue from there:";
      msg += spec_.converses ? " think briefly and answer the human now." : " think briefly and decide now with one tool call; if you are unsure, take the most likely option.";
      return msg;
    }
    // Answers without a tool call in a row, each followed by a reminder: one, for an MCP client four. Before a long edit
    // Gemini says what it is about to send and leaves the list of calls empty, more than once (docs/adr/0090).
    const int reminders = tier_.is_mcp() && !spec_.converses ? 4 : 1;
    if (empty_answers_ < reminders && res_.steps < spec_.max_steps) {
      ++empty_answers_;
      if (spec_.converses) return "Your answer was empty. Answer the human in words, or call one of your tools.";
      return tier_.is_mcp() ? "Nothing was done: the list `calls` was empty, the text of an answer changes nothing. Answer with exactly one "
                              "call in `calls` now: the first edit_file, small, or write_file with the whole file. The next edits go into "
                              "the next answers, one call each; the last one is your finishing tool (for example report)."
                            : "Finish by calling one of your tools (for example report). Do not answer in prose.";
    }
    return std::nullopt;
  }

  // The tools the answer called, their results into `results`; true when one of them ends the run.
  bool call_tools(const std::vector<const models::ContentBlock*>& uses, models::Message& results) {
    bool terminal = false;
    for (const auto* u : uses) {
      ToolOutcome out;
      try {
        out = host_.call({u->id, u->name, u->input_json});
      } catch (const std::exception& e) {
        out = {std::string("tool failed: ") + e.what(), true, false};
      }
      (void)journal_.step("tool", base::dump_json(json{{"name", u->name},
                                       {"input", json::parse(u->input_json, nullptr, false)},
                                       {"is_error", out.is_error},
                                       {"terminal", out.terminal},
                                       {"result", clip(out.content, 2000)}}));
      if (out.terminal && !terminal) {
        terminal = true;
        res_.terminal_tool = u->name;
        res_.terminal_input = u->input_json;
      }
      held_ += out.held;
      results.content.push_back(models::ContentBlock::make_tool_result(u->id, out.content, out.is_error));
      results.content.back().images = std::move(out.images);
    }
    return terminal;
  }

  const AgentSpec& spec_;
  IToolHost& host_;
  const project::ModelTier& tier_;
  models::RunJournal& journal_;
  AgentResult& res_;
  std::function<bool()> stop_now_;
  bool wrapping_up_ = false;  // the budget is used up, the next answer is the last
  int empty_answers_ = 0;  // answers without a tool call in a row
  int cuts_ = 0;           // answers cut at the output limit, each followed by a "decide now" (at most 3)
  std::chrono::milliseconds held_{0};  // what others worked in the calls of this step
};

}  // namespace

AgentResult AgentRunner::run(const AgentSpec& spec, IToolHost& host) {
  AgentResult res;
  auto t0 = std::chrono::steady_clock::now();
  // In mode mcp the client supplies the model, also of a tier karkas.toml does not define (docs/adr/0055, 0086).
  const auto tier = cfg_.role_tier(spec.tier);
  if (!tier) {
    res.outcome = "error";
    res.error = fmt::format("no [models.{}] in the config", spec.tier);
    return res;
  }
  // An MCP tier needs no model (its client runs its own): the run is journaled under the client's name (ADR 0056).
  res.model = models::tier_display_model(*tier);
  // Mode "mcp" (ADR 0024) or per-tier provider = "mcp" (ADR 0055): an MCP client answers the turns.
  const bool via_mcp = cfg_.mcp() || tier->is_mcp();
  res.provider = via_mcp ? "mcp" : tier->provider;
  if (auto p = models::check_price(cfg_, tier->provider, tier->model); !p && !via_mcp) {
    res.outcome = "error";
    res.error = p.error().message;
    return res;
  }
  auto provider = providers_(spec.tier);
  if (!provider) {
    res.outcome = "error";
    res.error = provider.error().message;
    return res;
  }
  const std::string role_name = role_name_of(spec);
  auto journal = models::RunJournal::open(root_, {spec.ticket, role_name, spec.block.empty() ? "root" : spec.block, res.provider, res.model,
                                                   spec.tier, spec.attempt});
  if (!journal) {
    res.outcome = "error";
    res.error = journal.error().message;
    return res;
  }
  res.journal = journal->path().filename().string();
  // Stop requests (ADR 0019): the process flag (SIGINT/SIGTERM) or the stop file of this
  // run (GUI). The file is looked at no more than every 200 ms; the HTTP transport and
  // the retry back-off ask the same scope while they wait.
  bool stop_seen = false;
  auto stop_checked = std::chrono::steady_clock::time_point{};
  base::CancelScope stop_scope([&] {
    if (stop_seen) return true;
    auto now = std::chrono::steady_clock::now();
    if (now - stop_checked < std::chrono::milliseconds(200)) return false;
    stop_checked = now;
    stop_seen = journal->stop_requested();
    return stop_seen;
  });

  auto req = first_request(cfg_, spec, *tier, host, res.journal);
  (void)journal->step("start", base::dump_json(json{{"role", to_string(spec.role)},
                                    {"block", spec.block},
                                    {"tier", spec.tier},
                                    {"system_tokens_est", base::estimate_tokens(spec.system_text)},
                                    {"context_tokens_est", base::estimate_tokens(spec.context_text)},
                                    {"effort", req.effort},
                                    {"history", spec.history.size()},
                                    {"task", clip(spec.task_text, 4000)},
                                    // What the model saw, so a run can be read back step by step.
                                    {"system", clip(spec.system_text, 65536)},
                                    {"context", clip(spec.context_text, 65536)}}));
  Turns turns(spec, host, *tier, *journal, res, [&] {
    if (!stop_seen) stop_seen = journal->stop_requested();  // unthrottled between steps
    return stop_seen || base::cancelled();
  });
  turns.run(**provider, req, t0);

  res.reads = host.reads();
  res.ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  auto cost = models::cost_usd(cfg_, tier->provider, tier->model, res.tokens);
  res.cost = cost ? *cost : 0.0;
  // A client's turns are an estimate until its session reports: at the list price of the model it runs, when known.
  if (res.cost <= 0 && tier->is_mcp()) {
    const auto model = models::list_price(tier->model) ? tier->model : models::client_model(tier->bound_client());
    res.cost = models::client_cost(cfg_, model, res.tokens).value_or(0.0);
  }
  std::string outcome = res.outcome == "terminal" ? res.terminal_tool : res.outcome;
  if (res.terminal_tool == "report") {
    auto j = json::parse(res.terminal_input, nullptr, false);
    if (j.is_object()) outcome = j.value("status", outcome);
  }
  (void)journal->step("end", base::dump_json(json{{"outcome", res.outcome}, {"terminal", res.terminal_tool}, {"reads", res.reads}}));
  auto row = journal->finish(res.tokens, res.cost, res.ms, res.steps, outcome, idx_);
  if (!row) spdlog::warn("agents: cannot finish run journal: {}", row.error().message);
  spdlog::info("agents: {} {} tier={} steps={} outcome={} in={} out={} cache_read={} usd={:.4f}", role_name, spec.block, spec.tier, res.steps,
               outcome, res.tokens.input, res.tokens.output, res.tokens.cache_read, res.cost);
  return res;
}

}  // namespace kk::agents
