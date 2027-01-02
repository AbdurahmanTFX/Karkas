#include "kk/agents/approve.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/analysis/cmake.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/api_edit.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/gen.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/taking.hpp"

namespace kk::agents {

namespace {

// The starter files of the blocks without one, and what to do next.
std::string flat_skeletons(Desk& desk, const project::Schema& s) {
  auto g = edit::write_skel(s, "all");
  if (!g) return "no skeletons: " + g.error().message + "\n";
  desk.reindex();
  return (g->written.empty() ? std::string() : "generated: " + base::join(g->written, ", ") + "\n") +
         (desk.cfg.mcp() ? "next: kk_implement (MCP; or `karkas implement all` in the background)\n" : "next: karkas implement all\n");
}

// Puts the folders of nodes back as karkas.toml has them.
class FoldersOfChange {
 public:
  explicit FoldersOfChange(project::Config& cfg) : cfg_(cfg), had_(cfg.shop.folders) {}
  ~FoldersOfChange() { cfg_.shop.folders = std::move(had_); }
  FoldersOfChange(const FoldersOfChange&) = delete;
  FoldersOfChange& operator=(const FoldersOfChange&) = delete;

 private:
  project::Config& cfg_;
  std::vector<std::string> had_;
};

// Where the AI of the user does the work no agent of Karkas is the next step (docs/adr/0123).
std::string without_agents(const std::string& said) {
  std::string out;
  bool more = false;
  for (const auto& line : base::split(said, '\n')) {
    if (line.starts_with("next: karkas ") || line.starts_with("then: karkas ")) more = true;
    else out += line + "\n";
  }
  return more ? out + "next: write the code the cards describe\n" : out;
}

Result<std::string> approved(Desk& desk, const std::string& what, const std::string& block);

}  // namespace

Result<std::string> approve(Desk& desk, const std::string& what, const std::string& block) {
  auto said = approved(desk, what, block);
  return said && desk.cfg.tool() ? without_agents(*said) : said;
}

namespace {

Result<std::string> approved(Desk& desk, const std::string& what, const std::string& block) {
  if (!what.starts_with("C-")) {  // a card that only names a node of the shop gets the rest first (docs/adr/0096)
    if (auto r = shop::fill_cards(desk.root, shop::open_shop(desk.root, desk.cfg)); !r) return kk::fail("approve", r.error().message);
  }
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  project::StateStore store(desk.root);
  if (what == "L0") {
    auto issues = project::check_schema(*s);
    if (project::has_errors(issues)) {
      if (card_errors(issues)) return kk::fail("approve", "fix the schema errors first:\n" + issues_text(issues) + kCorrectCards);
    }
    if (auto r = store.approve_l0(analysis::l0_hash(*s)); !r) return std::unexpected(r.error());
    const bool empty_groups = std::any_of(s->blocks.begin(), s->blocks.end(), [](const project::Block& b) { return b.kind == project::BlockKind::Group && b.children.empty(); });
    const auto laid = desk.lay_nodes();
    if (!project::flat_blocks(s->project) || empty_groups) return "L0 approved. next: karkas expand --all\n" + laid;
    return "L0 approved.\n" + laid + flat_skeletons(desk, *s);
  }
  if (what == "api") {
    auto issues = project::check_schema(*s);
    if (project::has_errors(issues)) return kk::fail("approve", "fix the schema errors first:\n" + issues_text(issues) + kCorrectCards);
    std::string out = desk.lay_nodes();
    auto files = analysis::collect_code_files(*s);
    if (project::flat_blocks(s->project)) {
      for (const auto& b : s->blocks) {
        if (b.has_code() && (block.empty() || project::Schema::is_under(block, b.id))) (void)store.clear_review(b.id);
      }
      return out + "nothing to freeze: outside C/C++ the fn lines of the cards are the contract\n" + flat_skeletons(desk, *s);
    }
    int n = 0;
    for (const auto& b : s->blocks) {
      if (!b.has_code()) continue;
      if (!block.empty() && !project::Schema::is_under(block, b.id)) continue;
      // Approving the contracts also confirms blocks marked needs_review, including blocks
      // without an api/ of their own (the entry), which have nothing to freeze.
      (void)store.clear_review(b.id);
      auto h = analysis::block_api_hash(files, b.id);
      if (h.empty()) continue;
      if (auto r = store.freeze_api(b.id, h); !r) return std::unexpected(r.error());
      ++n;
    }
    out += fmt::format("api frozen for {} blocks\n", n);
    if (analysis::has_own_cmake(desk.root)) {
      // An imported project keeps its own build: skeletons and mocks of native leaves only, no
      // probe and no CMakeLists.txt (ADR 0016).
      auto s2 = desk.schema();
      if (!s2) return std::unexpected(s2.error());
      (void)edit::write_skel(*s2, "all");
      (void)edit::write_mocks(*s2, "all");
      desk.reindex();
      out += "the project has its own CMakeLists.txt: Karkas does not generate it (add new source files to it yourself)\n"
             "next: contract tests in the project's test suite, then the code of one leaf at a time\n";
      return out;
    }
    // 13.1 step 7: deterministic generation.
    auto s2 = desk.schema();
    if (!s2) return std::unexpected(s2.error());
    (void)edit::write_probe(*s2);
    auto s3 = desk.schema();
    if (!s3) return std::unexpected(s3.error());
    (void)edit::write_skel(*s3, "all");
    (void)edit::write_mocks(*s3, "all");
    auto g = edit::write_cmake(*s3);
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
    const FoldersOfChange folders(desk.cfg);  // of nodes: their code is laid below, then the project knows as many as before
    for (const auto& f : c->folders) {
      if (std::error_code ec; !std::filesystem::is_directory(desk.root / f.value, ec)) {
        return kk::fail("approve", fmt::format("{}: the folder {} is gone, the code of its blocks lies there. Bring it back, or reject the change and take them again", what, f.value));
      }
      desk.cfg.shop.folders.push_back(f.value);
    }
    if (c->lang.set && project::is_auto_lang(s->project)) {
      if (auto checked = edit::check_diff(desk.root, c->diff); !checked) return std::unexpected(checked.error());
      else if (!checked->issues.empty()) return kk::fail("approve", "the change breaks the schema:\n" + issues_text(checked->issues));
      if (auto settled = edit::settle_auto_lang(desk.root, base::split_ws(c->lang.value)); !settled) return std::unexpected(settled.error());
      if (auto cfg = project::load_config(desk.root)) {
        cfg->shop.folders = desk.cfg.shop.folders;
        desk.cfg = std::move(*cfg);
      }
    }
    auto r = edit::apply_diff(desk.root, c->diff);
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
        current = std::string(base::trim(std::string_view(d.text).substr(7)));
        if (d.op == '+') fresh.push_back(current);
        continue;
      }
      if (!current.empty() && !edit::is_const_line(d.text) &&
          std::find(fresh.begin(), fresh.end(), current) == fresh.end()) {
        touched.insert(current);
      }
    }
    // The mechanical part of the change, written by the program (ADR 0026): its constants, and the
    // declarations of new fn whose types the header can take. The workers find them done.
    std::vector<std::string> mech;
    std::set<std::string> const_blocks;
    if (auto consts = edit::change_constants(c->diff); consts && !consts->empty()) {
      if (auto sc = project::load_schema(desk.root)) {
        if (auto w = edit::write_constants(*sc, *consts)) {
          mech.insert(mech.end(), w->begin(), w->end());
        } else {
          out += "constants not written (the worker adds them): " + w.error().message + "\n";
        }
      }
      for (const auto& k : *consts) const_blocks.insert(k.block);
    }
    if (auto sd = project::load_schema(desk.root)) {
      auto decl = edit::write_declarations(*sd, c->diff);
      mech.insert(mech.end(), decl.begin(), decl.end());
    }
    for (const auto& line : mech) out += line + "\n";
    // New constants keep a frozen contract: the frozen hash follows the header (no D05).
    if (auto sf = project::load_schema(desk.root)) {
      auto files = analysis::collect_code_files(*sf);
      for (const auto& id : const_blocks) {
        if (touched.contains(id) || !st || !st->frozen_api.contains(id)) continue;
        if (auto h = analysis::block_api_hash(files, id); !h.empty()) (void)store.freeze_api(id, h);
      }
    }
    desk.reindex();
    for (const auto& id : touched) {
      if (st && st->frozen_api.contains(id)) {
        (void)store.unfreeze_api(id);
        for (const auto& dep : analysis::Views(*desk.idx).dependent_blocks(id)) (void)store.mark_review(dep, "contract of " + id + " changed by " + what);
        out += fmt::format("{}: api unfrozen, dependents marked needs_review\n", id);
      }
    }
    // Note on the originating ticket ("orchestrator T-0051"), naming the blocks it opened: the
    // orchestrator reads it and goes there, not to a block unfrozen long before.
    std::vector<std::string> opened;
    for (const auto& id : touched) {
      if (st && st->frozen_api.contains(id)) opened.push_back(id);
    }
    for (const auto& part : base::split_ws(c->from.value)) {
      if (base::is_record_id(part) && part[0] == 'T') {
        desk.note(part, what + " approved" +
                         (opened.empty() ? std::string() : ": api of " + base::join(opened, ", ") + " unfrozen, its worker updates it") +
                         (mech.empty() ? std::string() : "; written by the program: " + base::join(mech, "; ")));
      }
    }
    std::vector<std::string> laid;
    out += desk.lay_nodes(&laid);
    for (const auto& id : laid) touched.erase(id);  // another variant came with its code: nobody has to follow the card
    // New blocks need an api/ from the architect, except imported code (files), which already has it, and what came
    // from the shop with its code; groups made only of such blocks need nothing either.
    auto fresh_schema = project::load_schema(desk.root);
    const auto files_now = fresh_schema ? analysis::collect_code_files(*fresh_schema) : std::vector<analysis::CodeFile>{};
    auto whole = [&](const project::Block& b) { return b.external() || (b.from_shop() && (!analysis::block_api_hash(files_now, b.id).empty() || analysis::without_headers(files_now, b.id))); };
    auto needs_expand = [&](const std::string& id) {
      if (!fresh_schema) return true;
      const auto* b = fresh_schema->find(id);
      if (b == nullptr) return false;
      if (whole(*b)) return false;
      if (project::flat_blocks(fresh_schema->project)) return b->kind == project::BlockKind::Group && b->children.empty();
      if (b->kind == project::BlockKind::Group) {
        auto leaves = fresh_schema->leaves_under(id);
        return leaves.empty() || std::any_of(leaves.begin(), leaves.end(), [&](const project::Block* l) { return !whole(*l); });
      }
      return true;
    };
    const std::string api = fresh_schema ? fresh_schema->project.dirs.api : "api";
    std::size_t imported = 0;
    for (const auto& id : fresh) {
      const auto* b = fresh_schema ? fresh_schema->find(id) : nullptr;
      if (needs_expand(id)) {
        out += fmt::format("next: karkas expand {}  (architect writes the {}/)\n", id, api);
      } else if (b == nullptr || !b->from_shop()) {
        ++imported;
      }
    }
    if (fresh_schema && project::flat_blocks(fresh_schema->project)) {
      if (auto g = edit::write_skel(*fresh_schema, "all"); g && !g->written.empty()) out += "generated: " + base::join(g->written, ", ") + "\n";
    } else if (imported > 0 && imported == fresh.size()) {
      out += "the blocks describe existing code (files): see them with karkas gui or karkas view\n";
      desk.reindex();
      return out;
    }
    // A change that came from a ticket continues there: the worker of each unfrozen block
    // brings its api/ in line with the card and implements it (ADR 0020).
    std::vector<std::string> from_tickets;
    for (const auto& part : base::split_ws(c->from.value)) {
      if (base::is_record_id(part) && part[0] == 'T') from_tickets.push_back(part);
    }
    if (!from_tickets.empty() && !touched.empty()) {
      for (const auto& tid : from_tickets) {
        const auto names = base::join(std::vector<std::string>(touched.begin(), touched.end()), ", ");
        out += fresh_schema && project::flat_blocks(fresh_schema->project)
                   ? fmt::format("next: karkas ticket run {}  (the workers bring {} in line with the cards)\n", tid, names)
                   : fmt::format("next: karkas ticket run {}  (the workers update the {}/ of {} to the cards)\n", tid, api, names);
      }
      if (!fresh_schema || !project::flat_blocks(fresh_schema->project)) out += "then: karkas approve api (freezes the updated contracts)\n";
      desk.reindex();
      return out;
    }
    if (fresh_schema && project::flat_blocks(fresh_schema->project)) {
      out += "next: karkas implement <block>, or karkas task \"...\" for a block that has its code\n";
      desk.reindex();
      return out;
    }
    for (const auto& id : touched) out += fmt::format("next: karkas expand {}  (the architect updates the {}/ to the new card)\n", id, api);
    out += "then: karkas approve api, karkas implement <block>\n";
    desk.reindex();
    return out;
  }
  return kk::fail("approve", "approve L0 | api [block] | C-NNNN");
}

}  // namespace

Result<std::string> reject(Desk& desk, const std::string& change_id) {
  if (auto r = desk.changes.set_status(change_id, "rejected"); !r) return std::unexpected(r.error());
  desk.reindex();
  return change_id + " rejected\n";
}

}  // namespace kk::agents
