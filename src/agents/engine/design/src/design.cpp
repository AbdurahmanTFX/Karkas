#include "kk/agents/design.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/architect.hpp"
#include "kk/agents/architect_tools.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"

namespace kk::agents {

namespace {

// What the architect is told about the human's prototype (docs/adr/0035).
std::string prototype_rules(const Sketch& s) {
  return "\n\nThe human drew a PROTOTYPE of this level (below). Build the schema from the idea AND the prototype. Keep its "
         "blocks (the same ids; a block may become a group, get a better purpose, kind or more ports), the functions and ports "
         "drawn under a block (the same direction and name, on that block or a block inside it; the type may be refined) and "
         "its dependencies (each 'dep a -> b' stays a link between a and b, or between blocks inside them, through the "
         "function or port it names; a dependency of a group expanded later is kept by its expansion). Develop the rest "
         "freely: shared types, the entry, ports, blocks the idea needs. A renamed block goes into report.map "
         "('prototype_id -> block_id'); a block, function or dependency of the prototype that is wrong for the idea is left out "
         "only with its reason in report.deviations, naming it. If the prototype is really bad in a critical "
         "place (a cycle of dependencies, a block with two jobs, a piece the idea cannot work without), write the cards as "
         "drawn and, after all cards are written, offer your variant of only those places with propose_alternative (title, "
         "reason, a KSL diff over your cards): the human chooses. Not a new design.\n" +
         sketch_text(s);
}

// The links the prototype asks of a group about to be expanded: kept by its children.
std::string prototype_hints(const fs::path& root, const project::Schema& schema, const std::string& group) {
  auto sk = load_sketch(root);
  if (!sk || sk->empty() || sk->sent.empty()) return {};
  auto check = check_sketch(*sk, shape_of(schema));
  std::vector<std::string> deps;
  for (std::size_t i = 0; i < sk->links.size() && i < check.links.size(); ++i) {
    if (check.links[i] == 1) continue;
    auto end = [&](const std::string& e) {
      auto it = check.found.find(e);
      return it != check.found.end() ? it->second : e;
    };
    auto a = end(sk->links[i].from);
    auto b = end(sk->links[i].to);
    if (a == group || b == group) deps.push_back(fmt::format("{} -> {}", a, b) + (sk->links[i].note.empty() ? "" : " (" + sk->links[i].note + ")"));
  }
  if (deps.empty()) return {};
  return "\nThe human's prototype also asks for these dependencies of " + group +
         "; keep each as a link between a child of it and the other block (or a block inside that): " + base::join(deps, "; ") + ".";
}

// The prototype after the architect: what is kept, renamed, left out, and the variants offered.
std::string prototype_summary(const fs::path& root, Sketch s, const project::Schema& schema, const ArchitectToolHost& host,
                              const std::string& sent) {
  // The file as it is now (the user may have moved the ghosts in karkas-gui while the architect worked).
  if (auto now = load_sketch(root); now && !now->empty() && now->scope == s.scope) s = *now;
  for (const auto& [k, v] : host.sketch_map()) s.map[k] = v;
  s.sent = sent;
  s.sent_at = base::unix_now();
  (void)save_sketch(root, s);
  auto c = check_sketch(s, shape_of(schema));
  auto pending = std::count(c.links.begin(), c.links.end(), -1);
  std::string out = fmt::format("prototype: {}/{} blocks kept, {}/{} dependencies kept{}\n", c.kept_blocks(), s.blocks.size(), c.kept_links(),
                                s.links.size(), pending > 0 ? fmt::format(", {} come with the expansion of their groups", pending) : "");
  for (const auto& [k, v] : s.map) out += fmt::format("renamed: {} -> {}\n", k, v);
  if (!host.deviations().empty()) out += "deviations: " + host.deviations() + "\n";
  for (const auto& g : c.gaps) out += "not kept: " + g + "\n";
  for (const auto& a : host.alternatives()) {
    auto id = a.substr(0, a.find(' '));
    out += fmt::format("alternative {} — approve it (karkas approve {}) or reject it (karkas change reject {})\n", a, id, id);
  }
  return out;
}

}  // namespace

Result<std::string> design(Desk& desk, const std::string& idea_in, const Sketch* sketch) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  std::string idea = idea_in.empty() && sketch != nullptr ? sketch->idea : idea_in;
  // A project that has its idea and cards keeps the idea: the text is what to change (docs/adr/0086). Without a text the
  // errors of its cards are the request.
  std::string request;
  if (!s->blocks.empty() && !idea.empty() && !s->project.idea.value.empty() && s->project.idea.value != idea) {
    request = "The human asks: " + std::exchange(idea, {});
  } else if (!s->blocks.empty() && card_errors(project::check_schema(*s))) {
    request = "Correct the errors of the cards and keep everything else as it is.";
  }
  if (sketch != nullptr && !sketch->scope.empty()) return kk::fail("design", "the prototype is drawn inside " + sketch->scope + ": karkas expand " + sketch->scope + " --sketch");
  if (!idea.empty() && s->project.idea.value != idea) {
    s->project.idea = {idea, {}, 0, 0, true};
    if (auto w = base::write_file(desk.root / "project.ksl", project::write_project(s->project)); !w) return std::unexpected(w.error());
    desk.reindex();
  }
  std::string the_idea = idea.empty() ? s->project.idea.value : idea;
  if (the_idea.empty()) return kk::fail("design", "no idea: karkas design \"<idea>\"");
  auto spec = cards_spec(desk, *s, request);
  if (request.empty()) spec.system_text = desk.prompt("architect", {{"job", "design the top level of the project"}, {"target", "the project"}});
  if (request.empty()) spec.task_text = fmt::format(
      "Idea: {}\nWrite the cards of 3-9 top-level blocks with write_card (ids without dots, plus shared.* under a "
      "'shared' group for common types), with purposes, kinds, threads, ports and links between leaves. Exactly one "
      "entry block. Groups get only purpose and kind now; they are expanded after approval.",
      the_idea);
  if (sketch != nullptr) spec.task_text += prototype_rules(*sketch);
  ArchitectToolHost host(desk.root, *desk.idx, "", frozen_set(desk.root));
  if (!request.empty()) host.allow_cards({});
  if (sketch != nullptr) host.set_sketch(*sketch);
  auto res = desk.run(spec, host);
  desk.reindex();
  if (res.outcome == "cancelled") return kk::fail("cancelled", "design stopped by the user");
  if (res.outcome == "error") return kk::fail("design", res.error);
  const auto change = proposed_by_architect(desk, res, "architect design");
  auto s2 = desk.schema();
  std::string out = analysis::Views(*desk.idx).overview();
  const auto left = s2 ? project::check_schema(*s2) : std::vector<project::Issue>{};
  out += issues_text(left);
  out += fmt::format("architect: {} files written, {} steps, ${:.4f}\n", host.written().size(), res.steps, res.cost);
  if (sketch != nullptr && s2) out += prototype_summary(desk.root, *sketch, *s2, host, "design");
  if (!change.empty()) out += fmt::format("proposed {0}: karkas approve {0} (or karkas change reject {0})\n", change);
  if (card_errors(left)) return out + "STOP: the cards still have errors (E above). " + kCorrectCards;
  out += "STOP: review the top level (karkas view, karkas gui), edit the cards if needed, then: karkas approve L0\n";
  return out;
}

Result<std::string> expand(Desk& desk, const std::string& block, bool all, const Sketch* sketch) {
  if (sketch != nullptr && (all || sketch->scope != block)) return kk::fail("expand", "the prototype is drawn on " + (sketch->scope.empty() ? std::string("the top level") : sketch->scope) + ": expand that group alone");
  auto expand_one = [&](const std::string& id) -> std::string {
    auto s = desk.schema();
    if (!s) return s.error().message;
    const auto* b = s->find(id);
    if (b == nullptr) return "unknown block " + id + "\n";
    bool group = b->kind == project::BlockKind::Group;
    AgentSpec spec;
    spec.role = Role::Architect;
    spec.role_name = "architect";
    spec.block = id;
    spec.tier = desk.tier_for("architect", "strong", id);
    std::error_code ec;
    auto api_dir = s->block_dir(id) / s->project.dirs.api;
    bool has_api = !group && fs::is_directory(api_dir, ec) && !fs::is_empty(api_dir, ec);
    const bool files_only = project::flat_blocks(s->project);
    std::string job = files_only ? group ? fmt::format("decompose group {} into 2-9 children (ids {}.<child>): their cards, with the fn lines, ports, links "
                                                       "and invariants of every leaf",
                                                       id, id)
                                         : fmt::format("complete the card of {}: its fn lines, ports, links and invariants", id)
                      : group ? fmt::format("decompose group {} into 2-9 children (ids {}.<child>) and write api/ headers "
                                          "for every child that is a leaf",
                                          id, id)
                      : has_api ? fmt::format("update the api/ headers of leaf {} to its card: keep the existing style, "
                                              "namespace and declarations, add or change only what the card requires",
                                              id)
                                : fmt::format("write the api/ headers of leaf {} from its card", id);
    job = project::in_own_folders(job, s->project.dirs);
    spec.system_text = desk.prompt("architect", {{"job", job}, {"target", id}});
    spec.context_text = context_for(desk, Role::Architect, id);
    spec.task_text = "Do it now: " + job + ". Keep links consistent with the neighbors shown above.";
    if (group) spec.task_text += sketch != nullptr ? prototype_rules(*sketch) : prototype_hints(desk.root, *s, id);
    spec.max_steps = desk.cfg.max_steps_architect;
    spec.max_tokens = desk.cfg.max_tokens_per_run * 2;
    spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
    ArchitectToolHost host(desk.root, *desk.idx, id, frozen_set(desk.root));
    if (sketch != nullptr && group) host.set_sketch(*sketch);
    auto res = desk.run(spec, host);
    desk.reindex();
    desk.say(fmt::format("expand {}: {} files, outcome {}", id, host.written().size(), res.outcome));
    std::string text = fmt::format("expand {}: {} files written ({}), ${:.4f}\n", id, host.written().size(), res.outcome, res.cost);
    if (!files_only) text += desk.lay_nodes();  // a node has its api/: nobody writes it (docs/adr/0096)
    if (sketch != nullptr && group) {
      if (auto after = desk.schema()) text += prototype_summary(desk.root, *sketch, *after, host, "expand");
    }
    return text;
  };
  // L0 must be approved first (13.1 step 3).
  auto st = project::StateStore(desk.root).load();
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  std::string out;
  if (st && st->l0_hash.empty()) out += "warning: L0 is not approved yet (karkas approve L0)\n";
  if (st && !st->l0_hash.empty() && st->l0_hash != analysis::l0_hash(*s)) out += "warning: L0 changed since it was approved\n";
  if (!all) return out + expand_one(block);
  std::set<std::string> done;
  for (int round = 0; round < 64; ++round) {
    if (base::cancel_requested()) return kk::fail("cancelled", out + "expand stopped by the user");
    auto cur = desk.schema();
    if (!cur) return std::unexpected(cur.error());
    auto files = analysis::collect_code_files(*cur);
    std::string next;
    for (const auto& b : cur->blocks) {
      if (done.contains(b.id)) continue;
      if (!block.empty() && block != "all" && !project::Schema::is_under(block, b.id)) continue;
      bool group_empty = b.kind == project::BlockKind::Group && b.children.empty();
      bool leaf_no_api = !project::flat_block(cur->project, b) && (b.kind == project::BlockKind::Leaf || (b.kind == project::BlockKind::Shared && b.id != "shared.probe")) &&
                         analysis::block_api_hash(files, b.id).empty() && !analysis::without_headers(files, b.id);
      if (group_empty || leaf_no_api) {
        next = b.id;
        break;
      }
    }
    if (next.empty()) break;
    done.insert(next);
    out += expand_one(next);
  }
  auto fin = desk.schema();
  if (fin) out += issues_text(project::check_schema(*fin));
  if (fin && project::flat_blocks(fin->project)) {  // a file is its own interface: no headers to write and to freeze (docs/adr/0086)
    out += done.empty() ? "nothing to expand: no group is without children, and outside C/C++ the card of a leaf is its whole contract\n" : "";
    return out + "STOP: review the schema, then: karkas implement all\n";
  }
  out += fmt::format("STOP: review the schema and the {}/ headers, then: karkas approve api\n", fin ? fin->project.dirs.api : "api");
  return out;
}

}  // namespace kk::agents
