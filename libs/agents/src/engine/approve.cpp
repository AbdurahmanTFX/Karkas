#include "kk/agents/approve.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/api_edit.hpp"
#include "kk/agents/changes.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/whole.hpp"
#include "kk/code/cmake.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/error.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/model.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/code_files.hpp"
#include "kk/index/state.hpp"
#include "kk/index/views.hpp"

namespace kk::agents {

namespace {

// The starter files of the blocks without one, and what to do next.
std::string flat_skeletons(Desk& desk, const core::Schema& s) {
  auto g = code::write_skel(s, "all");
  if (!g) return "no skeletons: " + g.error().message + "\n";
  desk.reindex();
  return (g->written.empty() ? std::string() : "generated: " + core::join(g->written, ", ") + "\n") +
         (desk.cfg.mcp() ? "next: kk_implement (MCP; or `karkas implement all` in the background)\n" : "next: karkas implement all\n");
}

}  // namespace

kk::Result<std::string> approve(Desk& desk, const std::string& what, const std::string& block) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  index::StateStore store(desk.root);
  if (what == "L0") {
    auto issues = core::check_schema(*s);
    if (core::has_errors(issues)) {
      if (card_errors(issues)) return kk::fail("approve", "fix the schema errors first:\n" + issues_text(issues) + kCorrectCards);
    }
    if (auto r = store.approve_l0(index::l0_hash(*s)); !r) return std::unexpected(r.error());
    const bool empty_groups = std::any_of(s->blocks.begin(), s->blocks.end(), [](const core::Block& b) { return b.kind == core::BlockKind::Group && b.children.empty(); });
    if (!core::flat_blocks(s->project) || empty_groups) return std::string("L0 approved. next: karkas expand --all\n");
    return "L0 approved.\n" + flat_skeletons(desk, *s);
  }
  if (what == "api") {
    auto files = index::collect_code_files(*s);
    auto issues = core::check_schema(*s);
    if (core::has_errors(issues)) return kk::fail("approve", "fix the schema errors first:\n" + issues_text(issues) + kCorrectCards);
    std::string out;
    if (core::flat_blocks(s->project)) {
      for (const auto& b : s->blocks) {
        if (b.has_code() && (block.empty() || core::Schema::is_under(block, b.id))) (void)store.clear_review(b.id);
      }
      return "nothing to freeze: outside C/C++ the fn lines of the cards are the contract\n" + flat_skeletons(desk, *s);
    }
    int n = 0;
    for (const auto& b : s->blocks) {
      if (!b.has_code()) continue;
      if (!block.empty() && !core::Schema::is_under(block, b.id)) continue;
      // Approving the contracts also confirms blocks marked needs_review, including blocks
      // without an api/ of their own (the entry), which have nothing to freeze.
      (void)store.clear_review(b.id);
      auto h = index::block_api_hash(files, b.id);
      if (h.empty()) continue;
      if (auto r = store.freeze_api(b.id, h); !r) return std::unexpected(r.error());
      ++n;
    }
    out += fmt::format("api frozen for {} blocks\n", n);
    if (code::has_own_cmake(desk.root)) {
      // An imported project keeps its own build: skeletons and mocks of native leaves only, no
      // probe and no CMakeLists.txt (ADR 0016).
      auto s2 = desk.schema();
      if (!s2) return std::unexpected(s2.error());
      (void)code::write_skel(*s2, "all");
      (void)code::write_mocks(*s2, "all");
      desk.reindex();
      out += "the project has its own CMakeLists.txt: Karkas does not generate it (add new source files to it yourself)\n"
             "next: contract tests in the project's test suite, then the code of one leaf at a time\n";
      return out;
    }
    // 13.1 step 7: deterministic generation.
    auto s2 = desk.schema();
    if (!s2) return std::unexpected(s2.error());
    (void)code::write_probe(*s2);
    auto s3 = desk.schema();
    if (!s3) return std::unexpected(s3.error());
    (void)code::write_skel(*s3, "all");
    (void)code::write_mocks(*s3, "all");
    auto g = code::write_cmake(*s3);
    if (!g) return std::unexpected(g.error());
    desk.reindex();
    out += desk.cfg.mcp() ? "generated: probe, skeletons, mocks, CMakeLists.txt\nnext: kk_implement (MCP; or `karkas implement all` in the background)\n"
                      : "generated: probe, skeletons, mocks, CMakeLists.txt\nnext: karkas implement all\n";
    return out;
  }
  if (what.starts_with("C-")) {
    auto c = desk.changes.load(what);
    if (!c) return std::unexpected(c.error());
    if (c->status.value != "pending") return kk::fail("approve", fmt::format("{} is {}", what, c->status.value));
    auto r = apply_diff(desk.root, c->diff);
    if (!r) return std::unexpected(r.error());
    if (!r->issues.empty()) return kk::fail("approve", "the change breaks the schema:\n" + issues_text(r->issues));
    if (auto w = desk.changes.set_status(what, "approved"); !w) return std::unexpected(w.error());
    std::string out = fmt::format("{} approved: {} card(s) written\n", what, r->files.size());
    // Contract changes of frozen blocks: unfreeze and mark dependents (12.4). Only card lines
    // touch a contract; a block that gains constants only keeps its frozen api/ (ADR 0026).
    auto st = store.load();
    std::set<std::string> touched;
    std::vector<std::string> fresh;
    std::string current;
    for (const auto& d : c->diff) {
      if (d.text.starts_with("@block ")) {
        current = std::string(core::trim(std::string_view(d.text).substr(7)));
        if (d.op == '+') fresh.push_back(current);
        continue;
      }
      if (!current.empty() && !is_const_line(d.text) &&
          std::find(fresh.begin(), fresh.end(), current) == fresh.end()) {
        touched.insert(current);
      }
    }
    // The mechanical part of the change, written by the program (ADR 0026): its constants, and the
    // declarations of new fn whose types the header can take. The workers find them done.
    std::vector<std::string> mech;
    std::set<std::string> const_blocks;
    if (auto consts = change_constants(c->diff); consts && !consts->empty()) {
      if (auto sc = core::load_schema(desk.root)) {
        if (auto w = write_constants(*sc, *consts)) {
          mech.insert(mech.end(), w->begin(), w->end());
        } else {
          out += "constants not written (the worker adds them): " + w.error().message + "\n";
        }
      }
      for (const auto& k : *consts) const_blocks.insert(k.block);
    }
    if (auto sd = core::load_schema(desk.root)) {
      auto decl = write_declarations(*sd, c->diff);
      mech.insert(mech.end(), decl.begin(), decl.end());
    }
    for (const auto& line : mech) out += line + "\n";
    // New constants keep a frozen contract: the frozen hash follows the header (no D05).
    if (auto sf = core::load_schema(desk.root)) {
      auto files = index::collect_code_files(*sf);
      for (const auto& id : const_blocks) {
        if (touched.contains(id) || !st || !st->frozen_api.contains(id)) continue;
        if (auto h = index::block_api_hash(files, id); !h.empty()) (void)store.freeze_api(id, h);
      }
    }
    desk.reindex();
    for (const auto& id : touched) {
      if (st && st->frozen_api.contains(id)) {
        (void)store.unfreeze_api(id);
        for (const auto& dep : index::Views(*desk.idx).dependent_blocks(id)) (void)store.mark_review(dep, "contract of " + id + " changed by " + what);
        out += fmt::format("{}: api unfrozen, dependents marked needs_review\n", id);
      }
    }
    // Note on the originating ticket ("orchestrator T-0051"), naming the blocks it opened: the
    // orchestrator reads it and goes there, not to a block unfrozen long before.
    std::vector<std::string> opened;
    for (const auto& id : touched) {
      if (st && st->frozen_api.contains(id)) opened.push_back(id);
    }
    for (const auto& part : core::split_ws(c->from.value)) {
      if (core::is_record_id(part) && part[0] == 'T') {
        desk.note(part, what + " approved" +
                         (opened.empty() ? std::string() : ": api of " + core::join(opened, ", ") + " unfrozen, its worker updates it") +
                         (mech.empty() ? std::string() : "; written by the program: " + core::join(mech, "; ")));
      }
    }
    // New blocks need an api/ from the architect, except imported code (files), which
    // already has it; groups made only of imported blocks need nothing either.
    auto fresh_schema = core::load_schema(desk.root);
    auto needs_expand = [&](const std::string& id) {
      if (!fresh_schema) return true;
      const auto* b = fresh_schema->find(id);
      if (b == nullptr) return false;
      if (b->external()) return false;
      if (core::flat_blocks(fresh_schema->project)) return b->kind == core::BlockKind::Group && b->children.empty();
      if (b->kind == core::BlockKind::Group) {
        auto leaves = fresh_schema->leaves_under(id);
        return leaves.empty() || std::any_of(leaves.begin(), leaves.end(), [](const core::Block* l) { return !l->external(); });
      }
      return true;
    };
    std::size_t imported = 0;
    for (const auto& id : fresh) {
      if (needs_expand(id)) {
        out += fmt::format("next: karkas expand {}  (architect writes the api/)\n", id);
      } else {
        ++imported;
      }
    }
    if (fresh_schema && core::flat_blocks(fresh_schema->project)) {
      if (auto g = code::write_skel(*fresh_schema, "all"); g && !g->written.empty()) out += "generated: " + core::join(g->written, ", ") + "\n";
    } else if (imported > 0 && imported == fresh.size()) {
      out += "the blocks describe existing code (files): see them with karkas gui or karkas view\n";
      desk.reindex();
      return out;
    }
    // A change that came from a ticket continues there: the worker of each unfrozen block
    // brings its api/ in line with the card and implements it (ADR 0020).
    std::vector<std::string> from_tickets;
    for (const auto& part : core::split_ws(c->from.value)) {
      if (core::is_record_id(part) && part[0] == 'T') from_tickets.push_back(part);
    }
    if (!from_tickets.empty() && !touched.empty()) {
      for (const auto& tid : from_tickets) {
        const auto names = core::join(std::vector<std::string>(touched.begin(), touched.end()), ", ");
        out += fresh_schema && core::flat_blocks(fresh_schema->project)
                   ? fmt::format("next: karkas ticket run {}  (the workers bring {} in line with the cards)\n", tid, names)
                   : fmt::format("next: karkas ticket run {}  (the workers update the api/ of {} to the cards)\n", tid, names);
      }
      if (!fresh_schema || !core::flat_blocks(fresh_schema->project)) out += "then: karkas approve api (freezes the updated contracts)\n";
      desk.reindex();
      return out;
    }
    if (fresh_schema && core::flat_blocks(fresh_schema->project)) {
      out += "next: karkas implement <block>, or karkas task \"...\" for a block that has its code\n";
      desk.reindex();
      return out;
    }
    for (const auto& id : touched) out += fmt::format("next: karkas expand {}  (the architect updates the api/ to the new card)\n", id);
    out += "then: karkas approve api, karkas implement <block>\n";
    desk.reindex();
    return out;
  }
  return kk::fail("approve", "approve L0 | api [block] | C-NNNN");
}

kk::Result<std::string> reject(Desk& desk, const std::string& change_id) {
  if (auto r = desk.changes.set_status(change_id, "rejected"); !r) return std::unexpected(r.error());
  desk.reindex();
  return change_id + " rejected\n";
}

}  // namespace kk::agents
