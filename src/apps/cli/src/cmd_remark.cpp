// karkas remark / karkas request (docs/adr/0064): messages between people about blocks. They never reach
// the AI: a remark can become a pin or a ticket, an accepted request becomes a ticket or a change.
#include <fmt/format.h>

#include <iostream>

#include "app.hpp"
#include "kk/edit/requests.hpp"
#include "kk/project/remarks.hpp"
#include "kk/project/schema.hpp"

namespace kk::cli {
namespace {

project::Schema schema_of(App& app) {
  auto s = project::load_schema(app.root());
  if (!s) die(s.error().str());
  return std::move(*s);
}

void need_block(const project::Schema& s, const std::string& block) {
  if (block != "root" && s.find(block) == nullptr) die(fmt::format("no block {} in the schema", block));
}

void print_thread(const std::vector<project::ThreadLine>& thread) {
  for (const auto& t : thread) std::cout << fmt::format("    {} {}: {}\n", t.date, t.who, t.text);
}

AutoRegister reg_remark([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("remark", "remarks: notes on a block for its owner; never sent to the AI (ADR 0064)");
  cmd->require_subcommand(1);
  static std::string block, text, at, by = "me", id, note;
  static bool all = false, bug = false;

  auto* add = cmd->add_subcommand("add", "leave a remark on a block");
  add->add_option("block", block, "block id (root = the project)")->required();
  add->add_option("text", text, "the remark, one line")->required();
  add->add_option("--at", at, "file:line it is about");
  add->add_option("--by", by, "who writes it (default: me)");
  add->callback([&app] {
    need_block(schema_of(app), block);
    auto r = project::add_remark(app.root(), project::Remark{.block = block, .at = at, .by = by, .text = text});
    if (!r) die(r.error().str());
    std::cout << r->id << " on " << r->block << "\n";
  });

  auto* list = cmd->add_subcommand("list", "open remarks (of one block, or all)");
  static std::string list_block;
  list->add_option("block", list_block, "only this block");
  list->add_flag("--all", all, "resolved and dismissed ones too");
  list->callback([&app] {
    auto rs = project::load_remarks(app.root());
    if (!rs) die(rs.error().str());
    int n = 0;
    for (const auto& r : *rs) {
      if (!list_block.empty() && r.block != list_block) continue;
      if (!all && r.status != "open") continue;
      ++n;
      std::cout << fmt::format("{}  {}  {}  by {}  {}{}: {}\n", r.id, r.status, r.block, r.by, r.created,
                               r.at.empty() ? std::string() : "  at " + r.at, r.text);
      print_thread(r.thread);
    }
    if (n == 0) std::cout << "no open remarks\n";
  });

  auto* reply = cmd->add_subcommand("reply", "answer a remark");
  reply->add_option("id", id, "R-NNNN")->required();
  reply->add_option("text", text, "the answer, one line")->required();
  reply->add_option("--by", by, "who answers (default: me)");
  reply->callback([&app] {
    if (auto r = project::reply_remark(app.root(), id, by, text); !r) die(r.error().str());
    std::cout << id << ": answered\n";
  });

  for (const auto& [name, status, help] : {std::tuple{"resolve", "resolved", "mark a remark resolved"},
                                           std::tuple{"dismiss", "dismissed", "dismiss a remark"},
                                           std::tuple{"reopen", "open", "open a remark again"}}) {
    auto* sub = cmd->add_subcommand(name, help);
    sub->add_option("id", id, "R-NNNN")->required();
    sub->add_option("note", note, "why (optional)");
    sub->add_option("--by", by, "who (default: me)");
    sub->callback([&app, status = std::string(status)] {
      if (auto r = project::reply_remark(app.root(), id, by, note, status); !r) die(r.error().str());
      std::cout << id << ": " << status << "\n";
    });
  }

  auto* pin = cmd->add_subcommand("pin", "make a remark a pin of its block (the AI working there will follow it)");
  pin->add_option("id", id, "R-NNNN")->required();
  pin->add_option("--by", by, "who pins it (default: me)");
  pin->callback([&app] {
    auto ref = project::remark_to_pin(app.root(), schema_of(app), id, by);
    if (!ref) die(ref.error().str());
    std::cout << id << " pinned as " << *ref << "\n";
  });

  auto* ticket = cmd->add_subcommand("ticket", "make a remark a ticket of its block (feature, or --bug)");
  ticket->add_option("id", id, "R-NNNN")->required();
  ticket->add_flag("--bug", bug, "a bug ticket instead of a feature");
  ticket->add_option("--by", by, "who (default: me)");
  ticket->callback([&app] {
    auto t = project::remark_to_ticket(app.root(), id, by, bug);
    if (!t) die(t.error().str());
    std::cout << id << " became " << *t << " (run it with karkas ticket run " << *t << ")\n";
  });
});

AutoRegister reg_request([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("request", "requests: one block's owner asks another's for something (ADR 0064)");
  cmd->require_subcommand(1);
  static std::string from, to, text, kind = "behaviour", by = "me", id, note;
  static std::vector<std::string> sketch;
  static bool all = false;

  auto* add = cmd->add_subcommand("add", "ask the owner of a block for a behaviour, a contract change or an answer");
  add->add_option("from", from, "the block asking (root = the project)")->required();
  add->add_option("to", to, "the block asked")->required();
  add->add_option("text", text, "what is needed, one line")->required();
  add->add_option("--kind", kind, "behaviour (default) | contract | question");
  add->add_option("--sketch", sketch, "for a contract: a KSL diff line of the wanted interface, e.g. \"+ fn size(Mesh) -> int\" (repeatable)");
  add->add_option("--by", by, "who asks (default: me)");
  add->callback([&app] {
    auto s = schema_of(app);
    need_block(s, from);
    need_block(s, to);
    auto q = project::add_request(app.root(), project::BlockRequest{.from = from, .to = to, .by = by, .kind = kind, .text = text, .sketch = sketch});
    if (!q) die(q.error().str());
    std::cout << q->id << ": " << q->from << " -> " << q->to << " (" << q->kind << ")\n";
  });

  auto* list = cmd->add_subcommand("list", "pending requests (to or from one block, or all)");
  static std::string list_block;
  list->add_option("block", list_block, "only requests to or from this block");
  list->add_flag("--all", all, "accepted, rejected and done ones too");
  list->callback([&app] {
    for (const auto& done : edit::finish_requests(app.root())) std::cout << done << ": done\n";
    auto qs = project::load_requests(app.root());
    if (!qs) die(qs.error().str());
    int n = 0;
    for (const auto& q : *qs) {
      if (!list_block.empty() && q.to != list_block && q.from != list_block) continue;
      if (!all && q.status != "pending") continue;
      ++n;
      std::string made = q.ticket.empty() ? q.change : q.ticket;
      std::cout << fmt::format("{}  {}  {}  {} -> {}  by {}  {}: {}{}\n", q.id, q.status, q.kind, q.from, q.to, q.by, q.created, q.text,
                               made.empty() ? std::string() : "  (" + made + ")");
      for (const auto& l : q.sketch) std::cout << "    " << l << "\n";
      print_thread(q.thread);
    }
    if (n == 0) std::cout << "no pending requests\n";
  });

  auto* accept = cmd->add_subcommand("accept", "accept a request: a ticket (behaviour) or a change proposal (contract)");
  accept->add_option("id", id, "Q-NNNN")->required();
  accept->add_option("--by", by, "who accepts (default: me)");
  accept->callback([&app] {
    auto q = edit::accept_request(app.root(), id, by);
    if (!q) die(q.error().str());
    if (!q->ticket.empty()) std::cout << id << " accepted: " << q->ticket << " (run it with karkas ticket run " << q->ticket << ")\n";
    if (!q->change.empty()) std::cout << id << " accepted: " << q->change << " (approve it with karkas approve " << q->change << ")\n";
  });

  auto* reject = cmd->add_subcommand("reject", "refuse a request, with a reason");
  reject->add_option("id", id, "Q-NNNN")->required();
  reject->add_option("reason", note, "why")->required();
  reject->add_option("--by", by, "who (default: me)");
  reject->callback([&app] {
    if (auto r = project::reply_request(app.root(), id, by, note, "rejected"); !r) die(r.error().str());
    std::cout << id << ": rejected\n";
  });

  auto* answer = cmd->add_subcommand("answer", "answer a question (it is done then)");
  answer->add_option("id", id, "Q-NNNN")->required();
  answer->add_option("text", note, "the answer, one line")->required();
  answer->add_option("--by", by, "who answers (default: me)");
  answer->callback([&app] {
    auto q = project::load_request(app.root(), id);
    if (!q) die(q.error().str());
    if (auto r = project::reply_request(app.root(), id, by, note, q->kind == "question" ? "done" : ""); !r) die(r.error().str());
    std::cout << id << (q->kind == "question" ? ": answered, done\n" : ": answered\n");
  });
});

}  // namespace
}  // namespace kk::cli
