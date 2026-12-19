#include "ticket_run.hpp"

#include <algorithm>
#include <deque>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "kk/agents/api_edit.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/repair.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/whole.hpp"
#include "kk/core/error.hpp"
#include "kk/core/model.hpp"
#include "kk/core/page.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"

namespace kk::agents {

using json = nlohmann::json;

std::deque<TicketPlan::Step> read_plan(const json& in) {
  std::deque<TicketPlan::Step> out;
  if (in.contains("next") && in["next"].is_array()) {
    for (const auto& st : in["next"]) {
      if (st.is_object()) out.push_back({sget(st, "block"), sget(st, "difficulty"), sget(st, "why")});
    }
  }
  return out;
}

std::string plan_text(const std::deque<TicketPlan::Step>& steps) {
  std::vector<std::string> parts;
  for (const auto& st : steps) parts.push_back(st.block + " (" + st.difficulty + ")");
  return core::join(parts, ", ");
}

// A plan that waited for a human's approval goes on after it (the orchestrator is not asked again).
fs::path TicketRun::plan_file() const {
  return desk_.root / ".karkas" / "tickets" / (id_ + ".plan.json");
}

void TicketRun::go_on_with_plan() {
  if (std::error_code ec; fs::exists(plan_file(), ec)) {
    auto j = json::parse(core::read_file(plan_file()).value_or("{}"), nullptr, false);
    auto change = j.is_object() ? sget(j, "change") : std::string();
    auto c = change.empty() ? kk::Result<core::Change>(kk::fail("plan", "none")) : desk_.changes.load(change);
    if (c && c->status.value == "approved" && !bug_) {
      plan_.steps = in_order(read_plan(j));
      plan_.going = !plan_.steps.empty();
      plan_.total = static_cast<int>(plan_.steps.size());
      if (plan_.going) {
        desk_.note(id_, change + " approved: the plan goes on with " + plan_text(plan_.steps));
        start_step();
      }
    }
    if (!c || c->status.value != "pending") fs::remove(plan_file(), ec);
  }
}

// Sends the next block of the plan, as if the orchestrator dispatched it.
void TicketRun::start_step() {
  auto st = plan_.steps.front();
  plan_.steps.pop_front();
  ++plan_.no;
  desk_.trail(id_, level_entry(0, "orchestrator",
                             {{"at", "root"}, {"pick", st.block}, {"difficulty", st.difficulty}, {"why", shorten(st.why, 160)}, {"plan", fmt::format("{}/{}", plan_.no, plan_.total)}}));
  desk_.say(fmt::format("plan {}/{}: {}", plan_.no, plan_.total, st.block));
  difficulty_ = st.difficulty;
  plan_.why = st.why;
  current_ = st.block;
}

// The blocks of a plan in the order of their links: a block after the blocks it uses (docs/adr/0085).
std::deque<TicketPlan::Step> TicketRun::in_order(std::deque<TicketPlan::Step> steps) {
  auto now = desk_.schema();
  if (!now) return steps;
  std::vector<std::string> ids;
  for (const auto& st : steps) ids.push_back(st.block);
  auto order = dependency_order(*now, ids);
  // The stylesheet comes after the pages and scripts whose classes it styles (docs/adr/0086).
  std::stable_partition(order.begin(), order.end(), [&](const std::string& b) { return !core::is_style_block(now->project, *now->find(b), desk_.root); });
  if (order == ids) return steps;
  std::deque<TicketPlan::Step> out;
  for (const auto& b : order) {
    auto it = std::find_if(steps.begin(), steps.end(), [&](const TicketPlan::Step& st) { return st.block == b; });
    out.push_back(*it);
    steps.erase(it);
  }
  desk_.note(id_, "the plan in the order of the links: " + core::join(order, ", "));
  return out;
}

// Blocks the approved changes of this ticket change in their cards that no run of the ticket
// finished: a plan that skipped one goes back to the orchestrator instead of closing.
std::vector<std::string> TicketRun::scope_not_done() {
  std::set<std::string> done(done_blocks_.begin(), done_blocks_.end());
  if (auto tk = desk_.tickets.load(id_)) {
    for (const auto& r : tk->result) {
      if (r.key != "fix" && r.key != "files") continue;
      auto colon = r.text.find(':');
      if (colon != std::string::npos) done.insert(r.text.substr(0, colon));
    }
  }
  std::vector<std::string> out;
  if (auto cs = desk_.changes.list()) {
    for (const auto& c : *cs) {
      if (c.status.value != "approved") continue;
      auto from = core::split_ws(c.from.value);
      if (std::find(from.begin(), from.end(), id_) == from.end()) continue;
      std::string at;
      for (const auto& d : c.diff) {
        if (d.text.starts_with("@block ")) {
          at = std::string(core::trim(std::string_view(d.text).substr(7)));
          continue;
        }
        if (at.empty() || is_const_line(d.text) || done.contains(at)) continue;
        if (std::find(out.begin(), out.end(), at) == out.end()) out.push_back(at);
      }
    }
  }
  return out;
}

// After a finished leaf of a feature: the next block of the plan, the end of the plan, or the
// orchestrator. Returns the finished ticket when the plan closes it.
TicketRun::Ended TicketRun::after_done() {
  // The named agent did the request: its ticket is over without one more decision (docs/adr/0072).
  if (!plan_.going && agent_.empty()) {
    current_ = "root";
    return std::nullopt;
  }
  if (!plan_.steps.empty()) {
    start_step();
    return std::nullopt;
  }
  plan_.going = false;
  if (auto missing = scope_not_done(); !missing.empty()) {
    desk_.note(id_, "the plan is done, but the approved changes of this ticket also change " + core::join(missing, ", ") +
                      ": back to the orchestrator");
    current_ = "root";
    return std::nullopt;
  }
  ask_skeletons();
  if (!asked_.empty()) {
    desk_.note(id_, "the plan is done, but other blocks are still asked for something: back to the orchestrator: " + shorten(asked_text("; "), 300));
    current_ = "root";
    return std::nullopt;
  }
  const std::string why = agent_.empty() ? std::string("the planned blocks are done") : "the " + agent_ + " did the request";
  desk_.trail(id_, level_entry(0, "orchestrator", {{"at", "root"}, {"outcome", "closed"}, {"why", why}}));
  return close({{"status", "done", {}, 0}, {"note", why + ": " + core::join(done_blocks_, ", "), {}, 0}});
}

}  // namespace kk::agents
