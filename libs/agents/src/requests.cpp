// Accepting requests between blocks (docs/adr/0064).
#include "kk/agents/requests.hpp"

#include <fmt/format.h>

#include "kk/agents/changes.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"

namespace kk::agents {

kk::Result<core::BlockRequest> accept_request(const std::filesystem::path& root, std::string_view id, std::string_view who) {
  auto q = core::load_request(root, id);
  if (!q) return std::unexpected(q.error());
  if (q->status != "pending") return kk::fail("request", fmt::format("{} is {}, not pending", q->id, q->status));
  if (q->kind == "question") return kk::fail("request", fmt::format("{} is a question: answer it (karkas request answer {} \"...\")", q->id, q->id));
  std::string made;
  if (q->kind == "behaviour") {
    core::TicketStore store(root);
    auto t = store.create(core::TicketKind::Feature, "human", q->text,
                          {fmt::format("request {} from {} by {}", q->id, q->from, q->by)}, q->to == "root" ? std::string_view() : std::string_view(q->to));
    if (!t) return std::unexpected(t.error());
    q->ticket = t->id;
    made = "ticket " + t->id;
  } else {
    // The sketch on the `to` block: a line naming a block first is kept as it is.
    std::string diff;
    if (q->sketch.empty() || q->sketch.front().find("@block") == std::string::npos) diff = "~ @block " + q->to + "\n";
    for (const auto& l : q->sketch) diff += l + "\n";
    auto c = propose_change(root, "request " + q->id, fmt::format("{} asks: {}", q->from, q->text), diff);
    if (!c) return std::unexpected(c.error());
    q->change = c->id;
    made = "change " + c->id;
  }
  q->status = "accepted";
  q->thread.push_back({core::today_date(), core::trim(who).empty() ? "me" : std::string(who), "accepted: " + made});
  if (auto w = core::save_request(root, *q); !w) return std::unexpected(w.error());
  return q;
}

std::vector<std::string> finish_requests(const std::filesystem::path& root) {
  std::vector<std::string> done;
  auto all = core::load_requests(root);
  if (!all) return done;
  core::TicketStore tickets(root);
  ChangeStore changes(root);
  for (auto& q : *all) {
    if (q.status != "accepted") continue;
    bool finished = !q.ticket.empty() || !q.change.empty();
    if (!q.ticket.empty()) {
      auto t = tickets.load(q.ticket);
      finished = finished && t && t->status.value == "closed";
    }
    if (!q.change.empty()) {
      auto c = changes.load(q.change);
      finished = finished && c && c->status.value == "approved";
    }
    if (!finished) continue;
    q.status = "done";
    q.thread.push_back({core::today_date(), "karkas", "done: " + (q.ticket.empty() ? q.change : q.ticket) + " finished"});
    if (core::save_request(root, q)) done.push_back(q.id);
  }
  return done;
}

}  // namespace kk::agents
