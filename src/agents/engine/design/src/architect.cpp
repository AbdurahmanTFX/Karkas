#include "kk/agents/architect.hpp"

#include <chrono>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/architect_tools.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/tickets.hpp"
#include "kk/project/validate.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/taking.hpp"

namespace kk::agents {

using json = nlohmann::json;

std::set<std::string> frozen_set(const fs::path& root) {
  std::set<std::string> out;
  auto st = project::StateStore(root).load();
  if (st) {
    for (const auto& [k, _] : st->frozen_api) out.insert(k);
  }
  return out;
}

LeafOutcome run_architect(Desk& desk, const std::string& block, const std::string& tid) {
  LeafOutcome out;
  out.status = "failed";
  auto s = desk.schema();
  const auto* b = s ? s->find(block) : nullptr;
  if (b == nullptr) {
    out.cause = s ? "unknown block " + block : s.error().message;
    return out;
  }
  const std::string job = project::in_own_folders(
      b->kind == project::BlockKind::Group
          ? fmt::format("change the design inside group {} as the ticket asks: its card, the cards of its children (ids {}.<child>) and "
                        "the api/ headers of its leaves; keep what the ticket does not touch as it is",
                        block, block)
          : fmt::format("change the card and the api/ headers of {} as the ticket asks; keep every other declaration", block),
      s->project.dirs);
  AgentSpec spec;
  spec.role = Role::Architect;
  spec.role_name = "architect";
  spec.block = block;
  spec.ticket = tid;
  spec.tier = desk.tier_for("architect", "strong", block);
  spec.system_text = desk.prompt("architect", {{"job", job}, {"target", block}});
  spec.context_text = context_for(desk, Role::Architect, block);
  if (auto t = desk.tickets.load(tid)) spec.task_text = project::path_view(*t, block) + "\n";
  spec.task_text += "Do it now: " + job + ". Keep links consistent with the neighbors shown above.";
  spec.max_steps = desk.cfg.max_steps_architect;
  spec.max_tokens = desk.cfg.max_tokens_per_run * 2;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  ArchitectToolHost host(desk.root, *desk.idx, block, frozen_set(desk.root));
  auto res = desk.run(spec, host);
  out.tokens = res.tokens;
  out.cost = res.cost;
  out.tier = spec.tier;
  out.attempts = 1;
  out.files = base::join(host.written(), ", ");
  auto in = json::parse(res.terminal_input.empty() ? "{}" : res.terminal_input, nullptr, false);
  if (res.outcome == "cancelled") {
    out.status = "cancelled";
  } else if (res.terminal_tool == "report" && in.is_object()) {
    out.status = sget(in, "status");
    out.fix = sget(in, "summary");
    if (out.fix.empty()) out.fix = sget(in, "fix");
    out.cause = sget(in, "cause");
  } else if (res.terminal_tool == "propose_change" && in.is_object()) {
    out.status = "needs_contract_change";
    out.cause = sget(in, "reason");
    for (const auto& l : base::split(sget(in, "diff"), '\n')) out.proposal.push_back(l);
  } else {
    out.cause = "the architect stopped: " + res.outcome + (res.error.empty() ? "" : " " + res.error);
  }
  return out;
}

AgentSpec cards_spec(Desk& desk, const project::Schema& s, const std::string& request) {
  AgentSpec spec;
  spec.role = Role::Architect;
  spec.role_name = "architect";
  spec.block = "root";
  spec.tier = desk.tier_for("architect", "strong", "");
  spec.system_text = desk.prompt("architect", {{"job", "change the cards of the project as your task asks"}, {"target", "only a group that has no children"}});
  spec.context_text = context_for(desk, Role::Architect, "");
  spec.task_text = fmt::format(
      "Idea: {}\nThe project has its cards already. {}\nwrite_card replaces a whole card, inside groups too: view it first and send every "
      "line that stays. Write only the cards this needs. A block that goes, and a port of a block whose {}/ is frozen, change with "
      "propose_change; it ends the run, so call it last.\n",
      s.project.idea.value, request, s.project.dirs.api);
  std::string errors;
  std::set<std::string> ids;
  for (const auto& i : project::check_schema(s)) {
    if (i.severity != 'E') continue;
    errors += i.str() + "\n";
    if (!i.block.empty() && ids.size() < 20) ids.insert(i.block);
  }
  if (!errors.empty()) spec.task_text += "Errors of the cards, correct all of them:\n" + base::truncate_utf8(errors, 6000) + "\n";
  for (const auto& id : ids) {
    const auto* b = s.find(id);  // a card that does not parse is shown as its file reads
    spec.task_text += "--- card of " + id + "\n" + (b != nullptr ? analysis::card_text_without_comments(*b) : base::read_file(s.block_dir(id) / "block.ksl").value_or(""));
  }
  spec.max_steps = desk.cfg.max_steps_architect;
  spec.max_tokens = desk.cfg.max_tokens_per_run * 2;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  return spec;
}

std::string proposed_by_architect(Desk& desk, const AgentResult& res, const std::string& from) {
  if (res.terminal_tool != "propose_change") return {};
  auto j = json::parse(res.terminal_input, nullptr, false);
  const auto s = desk.schema();
  const auto full = s ? shop::fill_change(*s, shop::open_shop(desk.root, desk.cfg), sget(j, "diff")) : Result<std::string>(sget(j, "diff"));
  auto d = full ? edit::parse_diff(*full) : std::unexpected(full.error());
  if (!d) return {};
  auto c = desk.changes.create(from, sget(j, "reason"), *d);
  return c ? c->id : std::string();
}

Corrected correct_cards(Desk& desk, const project::Schema& s, const std::string& tid, const std::vector<std::string>& scope) {
  auto spec = cards_spec(desk, s, "No ticket can run until the errors of the cards are corrected. Correct them and keep everything else as it is.");
  spec.ticket = tid;
  ArchitectToolHost host(desk.root, *desk.idx, "", frozen_set(desk.root));
  host.allow_cards(scope);
  host.need_no_errors();
  auto res = desk.run(spec, host);
  Corrected out;
  out.cancelled = res.outcome == "cancelled";
  out.files = base::join(host.written(), ", ");
  out.change = proposed_by_architect(desk, res, "architect " + tid);
  if (res.outcome == "error") out.error = res.error;
  desk.reindex();
  return out;
}

}  // namespace kk::agents
