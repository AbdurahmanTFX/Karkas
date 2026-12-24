#include "ticket_run.hpp"

#include <algorithm>
#include <expected>
#include <fmt/format.h>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/approve.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/tickets.hpp"
#include "kk/shop/taking.hpp"

namespace kk::agents {

// A change of cards outside the scope the human gave is refused: the blocks of a diff that lie outside ("" when none).
std::string TicketRun::outside_limit(const std::string& diff) const {
  std::vector<std::string> out;
  for (const auto& line : base::split(diff, '\n')) {
    auto at = line.find("@block ");
    if (limit_.empty() || at == std::string::npos) continue;
    auto words = base::split_ws(std::string_view(line).substr(at + 7));
    if (!words.empty() && !project::in_scope(limit_, words.front()) && std::find(out.begin(), out.end(), words.front()) == out.end()) {
      out.push_back(words.front());
    }
  }
  return base::join(out, ", ");
}

// The change an agent asks for, when it stays inside the scope of the ticket.
Result<project::Change> TicketRun::propose(const std::string& who, const std::string& reason, const std::string& diff) {
  if (auto out = outside_limit(diff); !out.empty()) {
    return kk::fail("scope", fmt::format("the cards of {} are outside the scope {} the human gave", out, limit_text_));
  }
  return shop::propose_change(desk_.root, who + " " + id_, shorten(reason, 200), diff);
}

// The ticket ends with a change that waits for the human, or with one nobody can apply.
std::string TicketRun::wait_for_change(const Result<project::Change>& c, const std::string& cause, const std::string& not_applicable) {
  return finish(project::TicketStatus::Escalated,
                {{"status", c ? "waiting" : "escalated", {}, 0},
                 {"cause", cause, {}, 0},
                 {"note", c ? c->id + " needs human approval (karkas approve " + c->id + ")" : not_applicable + ": " + c.error().message, {}, 0}});
}

// An approved change of the cards is news for its blocks: what they answered before it does not stand any more, and a
// block that was done is asked for the rest.
void TicketRun::card_changed(const std::string& change, const std::string& by) {
  auto c = desk_.changes.load(change);
  if (!c) return;
  const std::set<std::string> done(done_blocks_.begin(), done_blocks_.end());
  for (const auto& d : c->diff) {
    if (!d.text.starts_with("@block ")) continue;
    const auto blk = std::string(base::trim(std::string_view(d.text).substr(7)));
    if (blk == by) continue;
    if (done.contains(blk)) {
      ask_block(blk, fmt::format("its card changed after it was done ({}: {})", change, shorten(c->reason.value, 160)), by.empty() ? "the change" : by);
    } else {
      answered_.erase(blk);
    }
  }
}

// "Auto" ([agents] auto_approve): a proposed change is approved at once and the descent goes
// back to the orchestrator, which now finds the unfrozen api/ in its scope. At most 3 per run.
bool TicketRun::auto_approve(const std::string& change) {
  if (!desk_.cfg.auto_approve || auto_approved_ >= 3) return false;
  auto a = approve(desk_, change);
  if (!a) {
    desk_.note(id_, fmt::format("auto-approval of {} failed: {}", change, shorten(a.error().message, 200)));
    return false;
  }
  ++auto_approved_;
  card_changed(change, "");
  desk_.note(id_, change + " approved automatically (auto_approve)");
  desk_.say(fmt::format("{}: {} approved automatically", id_, change));
  current_ = "root";
  return true;
}

// Auto approves a worker's card diff in its own run, which goes on with the new card (ADR 0026).
LeafToolHost::ApproveNow TicketRun::approve_now(const std::string& block) {
  if (!desk_.cfg.auto_approve) return {};
  return [this, block](const std::string& reason, const std::string& diff) -> Result<std::string> {
    if (auto_approved_ >= 3) return kk::fail("auto", "three changes were approved automatically in this run already");
    if (auto out = outside_limit(diff); !out.empty()) {
      return kk::fail("scope", fmt::format("the human limited this ticket to {}: the cards of {} may not change", limit_text_, out));
    }
    auto c = shop::propose_change(desk_.root, "worker " + id_, shorten(reason.empty() ? "contract change requested by the worker" : reason, 200), diff);
    if (!c) return std::unexpected(c.error());
    auto a = approve(desk_, c->id);
    if (!a) {
      desk_.note(id_, fmt::format("auto-approval of {} failed: {}", c->id, shorten(a.error().message, 200)));
      return std::unexpected(a.error());
    }
    ++auto_approved_;
    card_changed(c->id, block);
    desk_.note(id_, fmt::format("{} approved automatically (auto_approve); the worker of {} goes on in the same run", c->id, block));
    desk_.say(fmt::format("{}: {} approved automatically", id_, c->id));
    desk_.reindex();
    return card_approved(block, c->id, *a);
  };
}

// What the worker reads after its change was approved in its run: its card as it reads now and what is its part.
std::string TicketRun::card_approved(const std::string& block, const std::string& change, const std::string& approval) {
  if (block == "root") {  // the repair agent works on every block (docs/adr/0085)
    return fmt::format("{} approved automatically (Auto): the cards read as you asked and the {}/ of their blocks is unfrozen. Go on.", change,
                       cards_.project.dirs.api);
  }
  std::string card;
  {
    std::lock_guard lk(desk_.mu);
    auto v = analysis::Views(*desk_.idx).view(block, 2);
    card = v ? *v : "";
  }
  std::string written;
  for (const auto& line : base::split(approval, '\n')) {
    if (base::contains(line, own("written to api/")) || base::contains(line, ": declared `")) written += line + "\n";
  }
  // An imported block has headers, not api/, and a change of it may only give it files (ADR 0027).
  auto now = desk_.schema();
  const auto* nb = now ? now->find(block) : nullptr;
  if (nb != nullptr && nb->external()) {
    return fmt::format("{} approved automatically (Auto). The card of {} now reads:\n{}\n{}The headers of this block are "
                       "unfrozen for this change and every file of its card (a new one too) is writable: add the "
                       "declarations the card names, if any, do your part and report done (api=changed only when you "
                       "changed a declaration of a header). Other blocks of the change are sent after yours.",
                       change, block, card, written.empty() ? "" : "Written by the program:\n" + written);
  }
  if (now && project::flat_blocks(now->project)) {
    return fmt::format("{} approved automatically (Auto). The card of {} now reads:\n{}\nBring the files of the block in line with it and report "
                       "done when the tests pass. Other blocks of the change are sent after yours.",
                       change, block, card);
  }
  return fmt::format("{} approved automatically (Auto). The card of {} now reads:\n{}\n{}{}/ is unfrozen for this change: "
                     "bring it in line with the card, then the impl, and report done with api=changed when the tests "
                     "pass. Other blocks of the change are sent after yours.",
                     change, block, card, written.empty() ? "" : "Written by the program:\n" + written, cards_.project.dirs.api);
}

void TicketRun::ask_block(const std::string& block, const std::string& what, const std::string& by) {
  if (!project::in_scope(limit_, block)) {
    done_lines_.push_back({"note", fmt::format("{} names work outside the scope: {}: {}", by, block, shorten(what, 200)), {}, 0});
    return;
  }
  auto& list = asked_[block];
  const auto text = fmt::format("{} (asked by {})", shorten(what, 300), by);
  if (std::find(list.begin(), list.end(), text) == list.end()) list.push_back(text);
  // It may be sent once more for it, twice in a run: two blocks that ask each other end at the orchestrator.
  if (answered_.contains(block) && ++sent_again_[block] <= 2) answered_.erase(block);
}

std::string TicketRun::asked_text(const std::string& sep) const {
  std::vector<std::string> out;
  for (const auto& [blk, whats] : asked_) {
    for (const auto& w : whats) out.push_back(blk + ": " + w);
  }
  return base::join(out, sep);
}

// A block of this ticket that uses one whose code is only the generated skeleton does not work yet: asked once.
void TicketRun::ask_skeletons() {
  auto now = desk_.schema();
  if (!now) return;
  std::map<std::string, bool> only_skeleton;
  for (const auto& f : analysis::collect_code_files(*now)) {
    if (f.role != "impl" || f.block.empty()) continue;
    auto [it, added] = only_skeleton.try_emplace(f.block, true);
    it->second = it->second && f.skeleton;
  }
  const auto changed = changed_blocks();
  for (const auto& l : now->links()) {
    if (l.kind != project::LinkKind::Call && l.kind != project::LinkKind::Use) continue;
    auto it = only_skeleton.find(l.dst_block);
    if (it == only_skeleton.end() || !it->second || !changed.contains(l.src_block) || answered_.contains(l.dst_block)) continue;
    if (!project::in_scope(limit_, l.dst_block) || !skeletons_said_.insert(l.dst_block).second) continue;
    ask_block(l.dst_block, fmt::format("its code is still the generated skeleton and {} uses it", l.src_block), "the program");
  }
}

}  // namespace kk::agents
