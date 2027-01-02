#include "ticket_run.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/whole.hpp"
#include "kk/agents/worker.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/requests.hpp"
#include "kk/models/launcher.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The tickets of a project share one list of behaviour tests: the list of another ticket is gone.
void drop_list_of_another(const fs::path& ticket_tests, const std::string& id) {
  if (auto old_list = base::read_file(ticket_tests);
      old_list && !old_list->starts_with("# " + id + "\n") && !old_list->starts_with("# " + id + " ")) {
    std::error_code ec;
    fs::remove(ticket_tests, ec);
  }
}

// The cost of a ticket's runs since `since` (docs/adr/0031): a run whose turns a Claude Code session Karkas
// launched served costs what that session reported (.karkas/mcp/launch/costs.jsonl, at list prices, every
// try of it counted: a refused one too); the others what their journal holds (the estimate from the turns).
struct TicketCost {
  int runs = 0;
  int sessions = 0;  // runs counted by what their session reported
  int unpriced = 0;  // of them: the tokens are known, the price of the model is not
  std::int64_t input = 0, output = 0, cache_write = 0, cache_read = 0;
  double usd = 0;
};

TicketCost ticket_cost(const fs::path& root, const std::string& ticket, std::int64_t since) {
  struct Row {
    double usd = 0;
    bool priced = false;
    std::int64_t in = 0, out = 0, cw = 0, cr = 0;
  };
  std::map<std::string, Row> session;
  for (const auto& line : base::split(base::read_file(root / ".karkas/mcp/launch/costs.jsonl").value_or(""), '\n')) {
    auto j = json::parse(line, nullptr, false);
    if (!j.is_object() || !j.contains("run") || !j["run"].is_string()) continue;
    auto& r = session[j["run"].get<std::string>()];
    r.usd += j.value("cost_usd", 0.0);
    r.priced = r.priced || j.contains("cost_usd");
    if (j.contains("usage") && j["usage"].is_object()) {
      r.in += j["usage"].value("input_tokens", std::int64_t{0});
      r.out += j["usage"].value("output_tokens", std::int64_t{0});
      r.cw += j["usage"].value("cache_creation_input_tokens", std::int64_t{0});
      r.cr += j["usage"].value("cache_read_input_tokens", std::int64_t{0});
    }
  }
  TicketCost tc;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(root / ".karkas" / "runs", ec)) {
    if (!e.is_regular_file(ec) || e.path().extension() != ".jsonl") continue;
    auto text = base::read_file(e.path());
    if (!text) continue;
    auto lines = base::split(*text, '\n');
    if (lines.empty()) continue;
    auto start = json::parse(lines.front(), nullptr, false);
    if (!start.is_object() || start.value("type", "") != "run_start" || start.value("ticket", "") != ticket ||
        start.value("ts", std::int64_t{0}) < since) {
      continue;
    }
    ++tc.runs;
    const auto name = e.path().filename().string();
    if (auto s = session.find(name); s != session.end()) {
      ++tc.sessions;
      tc.unpriced += s->second.priced ? 0 : 1;
      tc.usd += s->second.usd;
      tc.input += s->second.in;
      tc.output += s->second.out;
      tc.cache_write += s->second.cw;
      tc.cache_read += s->second.cr;
      continue;
    }
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
      auto end = json::parse(*it, nullptr, false);
      if (!end.is_object() || end.value("type", "") != "run_end") continue;
      tc.usd += end.value("cost_usd", 0.0);
      tc.input += end.value("input_tokens", std::int64_t{0});
      tc.output += end.value("output_tokens", std::int64_t{0});
      tc.cache_write += end.value("cache_write_tokens", std::int64_t{0});
      tc.cache_read += end.value("cache_read_tokens", std::int64_t{0});
      break;
    }
  }
  return tc;
}

}  // namespace

TicketRun::TicketRun(Desk& d, const project::Ticket& t, project::Schema with_cards, bool forced)
    : desk_(d),
      id_(t.id),
      cards_(std::move(with_cards)),
      force_(forced),
      bug_(t.kind_enum() == project::TicketKind::Bug),
      request_(request_of(t)),
      fresh_(std::none_of(t.trail.begin(), t.trail.end(), [](const project::TrailEntry& e) { return e.type == project::TrailEntry::Type::Level; })),
      begin_(t.scope.set ? project::scope_blocks(t.scope.value) : std::vector<std::string>{}),
      limit_(t.origin.value == "assistant" ? std::vector<std::string>{} : begin_),
      limit_text_(base::join(limit_, ", ")),
      agent_(t.agent.set ? t.agent.value : std::string()),
      testers_(desk_.cfg.tester_on || agent_ == "tester"),
      // Imported code keeps its own way (its build may take minutes, its blocks are checked by compiling their files).
      whole_(std::none_of(cards_.blocks.begin(), cards_.blocks.end(), [](const project::Block& b) { return b.external(); }) &&
            (agent_.empty() || agent_ == "worker")),
      ticket_tests_(d.root / ".karkas" / "cache" / "ticket_tests.txt"),
      started_(base::unix_now()),
      record_(d.root, id_) {
  drop_list_of_another(ticket_tests_, id_);
}

Result<std::string> TicketRun::run() {
  if (auto end = check_before()) return *end;
  if (bug_) {
    if (auto end = go_on_at_the_try()) return *end;
    current_ = "root";
  }
  go_on_with_plan();
  // A scoped ticket's first run starts at its block: no orchestrator decision is needed to pick it
  // (deterministic first, 0.2); later runs and anything that comes back up go to the orchestrator,
  // which may pick only inside the scope. Several blocks, or an agent the human named, are the orchestrator's
  // to place first (docs/adr/0072).
  if (begin_.size() == 1 && agent_.empty() && !plan_.going &&
      fresh_) {
    const bool bound = !limit_.empty();
    desk_.trail(id_, level_entry(0, bound ? "human" : "assistant",
                                 {{"at", "root"}, {"pick", begin_.front()}, {"why", bound ? "the human limited the request to this block" : "the work begins here"}}));
    desk_.say(fmt::format("{}: {} {}", id_, bound ? "scoped to" : "begins at", begin_.front()));
    current_ = begin_.front();
  }
  if (auto end = build_asked()) return *end;
  if (whole_ && before_.known && agent_.empty() && !plan_.going && current_ == "root" && limit_.size() != 1) {
    if (const auto tier = one_session(desk_, cards_, limit_)) {
      if (auto end = by_one(limit_, *tier, "")) return *end;
    }
  }
  // The repair of the last run broke: its worker goes on with what broke it, nobody looks for the block again (docs/adr/0100).
  if (bug_ && !force_ && !one_tried_ && !record_.how().empty() && cards_.find(record_.at()) != nullptr) current_ = record_.at();
  for (int n = 0; n < kMaxVisits; ++n) {
    if (base::cancel_requested()) return stopped("", current_);
    auto s = desk_.schema();
    if (!s) return std::unexpected(s.error());
    auto ticket = desk_.tickets.load(id_);
    if (!ticket) return std::unexpected(ticket.error());
    if (current_ != "root" && !project::in_scope(limit_, current_)) {
      // Going up past the scope (not_here twice on its level): the orchestrator decides, inside the scope.
      desk_.note(id_, fmt::format("{} is outside the scope {} the human gave: back to the orchestrator", current_, limit_text_));
      current_ = "root";
    }
    const project::Block* b = current_ == "root" ? nullptr : s->find(current_);
    if (current_ != "root" && b == nullptr) return kk::fail("ticket", "unknown block " + current_);
    if (auto step = visit({&*s, &*ticket, b}); step.ends()) return step.text();
  }
  return finish(project::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"note", "descent did not converge", {}, 0}});
}

TicketRun::Step TicketRun::visit(const Visit& at) {
  if (at.b != nullptr && (agent_ == "tester" || agent_ == "architect")) return named_agent(at);
  if (at.b == nullptr || at.b->kind == project::BlockKind::Group) return decide(at);
  if (auto step = plan_by_one(*at.s); !step.goes_on()) return step;
  if (auto end = build_in_the_way(*at.s)) return *end;
  return work(at);
}

// The ticket's cost line. In mode mcp with launched sessions (ADR 0029) the sessions' own cost, read when they
// have ended (docs/adr/0031): the estimate from the turns was 3-5x below it on Endless Sky.
std::string TicketRun::cost_line() {
  if (desk_.cfg.mcp() && desk_.launcher) {
    (void)desk_.launcher->settle(30);
    auto tc = ticket_cost(desk_.root, id_, started_);
    if (tc.sessions > 0) {
      return fmt::format("in={} out={} cache_write={} cache_read={} usd={:.4f} ({} of {} run(s) by what their sessions "
                         "reported, at list prices{}{})",
                         tc.input, tc.output, tc.cache_write, tc.cache_read, tc.usd, tc.sessions, tc.runs,
                         tc.unpriced > 0 ? fmt::format("; {} without a known price", tc.unpriced) : std::string(),
                         tc.sessions < tc.runs ? "; the others estimated from their turns" : "");
    }
  }
  return fmt::format("in={} out={} cache_write={} cache_read={} usd={:.4f}{}", total_.input, total_.output, total_.cache_write(),
                     total_.cache_read, cost_, desk_.cfg.mcp() ? " (MCP: an estimate of the client's tokens from the turns)" : "");
}

std::string TicketRun::finish(project::TicketStatus st, std::vector<project::ResultLine> lines) {
  {
    std::error_code ec;
    fs::remove(ticket_tests_, ec);
  }
  // The status line stays first: it starts a result block (the path view finds the latest).
  if (!done_lines_.empty()) lines.insert(lines.begin() + (lines.empty() ? 0 : 1), done_lines_.begin(), done_lines_.end());
  lines.push_back({"state", desk_.state_hash(), {}, 0});
  lines.push_back({"cost", cost_line(), {}, 0});
  // Pins kept only while this ticket ran come off now (docs/adr/0059).
  if (st == project::TicketStatus::Closed) {
    record_.forget();
    if (auto s = desk_.schema()) {
      for (const auto& ref : project::release_pins(*s, id_)) lines.push_back({"note", "unpinned " + ref, {}, 0});
    }
    clear_unfinished(desk_, [&](const std::string&, const std::string& reason) { return base::contains(reason, "(" + id_ + ")"); });
  }
  (void)desk_.tickets.add_result(id_, lines);
  desk_.set_status(id_, st);
  if (st == project::TicketStatus::Closed) (void)edit::finish_requests(desk_.root);  // docs/adr/0064
  desk_.reindex();
  auto fin = desk_.tickets.load(id_);
  return fin ? project::write_ticket(*fin) : id_ + "\n";
}

// Stopped by the user (ADR 0019): a note on the trail, the ticket open again so that
// `karkas ticket run` continues it; no escalation.
Result<std::string> TicketRun::stopped(const std::string& role, const std::string& at) {
  desk_.note(id_, fmt::format("stopped by the user at {}{}", at, role.empty() ? "" : " (" + role + ")"));
  // Blocks finished before the stop keep their result lines (what changed, which files).
  if (!done_lines_.empty()) {
    std::vector<project::ResultLine> lines = {{"status", "stopped", {}, 0}};
    lines.insert(lines.end(), done_lines_.begin(), done_lines_.end());
    // The fingerprint like any result: the next run tells "the project changed since" from
    // "nothing changed" (without it, the orchestrator was told "an older run").
    lines.push_back({"state", desk_.state_hash(), {}, 0});
    lines.push_back({"cost", cost_line(), {}, 0});
    (void)desk_.tickets.add_result(id_, lines);
  }
  desk_.set_status(id_, project::TicketStatus::Open);
  desk_.reindex();
  desk_.say(id_ + " stopped by the user");
  return kk::fail("cancelled", fmt::format("{} stopped by the user at {}; continue with: karkas ticket run {}", id_, at, id_));
}

// What a leaf answered goes on the trail as a fact right after its outcome: the agents
// above see it in their path view (earlier descents), not only the human in the result.
void TicketRun::answer_fact(const std::string& block, const std::string& status, const std::string& text) {
  if (text.empty()) return;
  project::TrailEntry f;
  f.type = project::TrailEntry::Type::Fact;
  f.text = shorten(block + " " + status + ": " + text, 240);
  desk_.trail(id_, f);
}

// The part of the ticket that belongs to the current block is in place: its lines of the result.
void TicketRun::part_done(const std::string& what, const std::string& files) {
  done_lines_.push_back({"fix", current_ + ": " + what, {}, 0});
  if (!files.empty()) done_lines_.push_back({"files", current_ + ": " + files, {}, 0});
}

void TicketRun::spend(const models::Tokens& tokens, double usd) {
  total_ += tokens;
  cost_ += usd;
}

}  // namespace kk::agents
