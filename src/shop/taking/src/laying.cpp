#include <fmt/format.h>

#include <algorithm>
#include <regex>
#include <set>
#include <utility>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/cmake.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/state.hpp"
#include "kk/project/words.hpp"
#include "kk/shop/taking.hpp"
#include "pieces.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

using project::Block;
using project::Schema;

namespace {

struct Fresh {
  std::string block;
  const Node* node = nullptr;
  std::string variant, language;  // "python.sqlite", "python"
  std::map<std::string, std::string> files;  // from the root of the project -> text
  std::string instead;  // the variant of the library whose code stands there, untouched
};

// The name of a test as the project lists it (docs/adr/0096, evidence): with its file, in Python with its class.
std::string listed_name(const Fresh& f, const project::Dirs& dirs, const project::Proof& p) {
  const auto name = case_name(f.language, p);
  for (const auto& [path, text] : f.files) {
    const auto at = text.find(name);
    if (at == std::string::npos || !base::contains(path, "/" + dirs.tests + "/")) continue;
    if (f.language == "cpp") return fmt::format("{}/contract: {}", f.block, name);
    if (f.language != "python") return path + " > " + name;
    static const std::regex kClass("(^|\n)class ([A-Za-z_][A-Za-z0-9_]*)");
    std::string owner;
    const auto above = text.substr(0, at);
    for (std::sregex_iterator it(above.begin(), above.end(), kClass), end; it != end; ++it) owner = (*it)[2].str() + "::";
    return path + "::" + owner + name;
  }
  return name;
}

// The words these claims are made of, with everything their definitions name.
std::vector<project::Word> words_of(const project::Words& words, const Block& card) {
  std::vector<std::string> open;
  for (const auto& g : card.gives) {
    open.insert(open.end(), g.claim.args.begin(), g.claim.args.end());
    open.insert(open.end(), g.claim.when.begin(), g.claim.when.end());
  }
  std::set<std::string> seen;
  std::vector<project::Word> out;
  while (!open.empty()) {
    const auto name = std::move(open.back());
    open.pop_back();
    const auto* w = words.find(name);
    if (w == nullptr || !seen.insert(name).second) continue;
    out.push_back(*w);
    for (const auto* list : {&w->is, &w->of, &w->excludes}) open.insert(open.end(), list->begin(), list->end());
  }
  return out;
}

// A text of somebody between the quotes of CMake: it stays a text.
std::string in_quotes(std::string_view text) {
  std::string out;
  for (const char ch : text) {
    if (ch == '"' || ch == '\\' || ch == '$') out += '\\';
    out += ch == '\n' ? ' ' : ch;
  }
  return out;
}

struct Layer {
  const fs::path& root;
  const Catalogue& c;
  Laid out;

  // Blocks that come from the shop and have no code yet, a skeleton is none, or untouched code of another variant than their card says.
  std::vector<Fresh> find(const Schema& s, std::vector<std::string>& skeletons) {
    std::set<std::string> written;
    std::map<std::string, std::vector<std::string>> stubs;
    for (const auto& f : analysis::collect_code_files(s)) {
      if (f.skeleton) stubs[f.block].push_back(f.path);
      else if (f.lines > 0) written.insert(f.block);
    }
    std::vector<Fresh> fresh;
    for (const auto& b : s.blocks) {
      const auto from = b.from_shop();
      if (!from || b.ports.empty() || b.external()) continue;
      const auto* n = c.find(from->node);
      const auto there = n != nullptr && written.contains(b.id) ? untouched_variant(s, b.id, *n) : "";
      if (written.contains(b.id) && (there.empty() || (from->version != 0 && from->version != n->version))) continue;
      if (n == nullptr || !n->block) {
        out.notes.push_back(fmt::format("{}: the library has no block {}, its code has to be written", b.id, from->node));
        continue;
      }
      if (from->version != 0 && from->version != n->version) {
        out.notes.push_back(fmt::format("{}: the library has version {} of {}, the card names {}: take it again", b.id, n->version, n->id, from->version));
        continue;
      }
      // A card that names no language is content with the one that is there.
      const auto variant = variant_for(s.project, *n, from->lang.empty() ? std::string(language_of(there)) : from->lang, bases_named(*from));
      if (variant == there && !b.parts.empty()) continue;
      if (base_of(variant) != from->base) {
        out.notes.push_back(fmt::format("{}: the library has no code of {} that stands on {}, its code has to be written", b.id, n->id, from->base));
        continue;
      }
      if (variant.empty()) continue;  // the plan said so
      if (const auto why = there.empty() ? "" : in_the_way(s, b.id, *n, there, variant); !why.empty()) {
        out.notes.push_back(why);
        continue;
      }
      fresh.push_back({b.id, n, variant, language_of(variant), files_in(s, b.id, *n, variant), there});
      for (const auto& f : stubs[b.id]) skeletons.push_back(f);
    }
    return fresh;
  }

  // What the other variant had and this one has not.
  void clear(const Schema& s, const Fresh& f) {
    if (f.instead.empty()) return;
    const auto folder = s.block_dir(f.block);
    std::vector<std::string> gone;
    for (const auto& [path, text] : files_in(s, f.block, *f.node, f.instead)) {
      if (f.files.contains(path)) continue;
      gone.push_back(path);
      std::error_code ec;
      auto at = root / path;
      while (at != folder && fs::remove(at, ec)) at = at.parent_path();  // a folder only when nothing is left in it
    }
    if (!gone.empty()) out.notes.push_back(fmt::format("{}: gone with its code of {}: {}", f.block, f.instead, base::join(gone, ", ")));
  }

  // Each block is one part, as the node was measured: its tests name it.
  VoidResult name_part(const Schema& s, const Fresh& f) const {
    Block b = *s.find(f.block);
    if (!f.instead.empty()) b = project::without_formula(std::move(b));  // it was that of the other code
    const auto& name = f.node->block->parts.front().name;
    if (b.part(name) != nullptr) return {};
    project::PartDecl part;
    part.name = name;
    b.parts = {part};
    return base::write_file(root / b.file, project::write_block(b));
  }

  void formula(edit::Marks& marks, const Fresh& f) {
    const auto& card = *f.node->block;
    const auto& part = card.parts.front().name;
    const auto id = f.block + ":" + part;
    const auto& words = marks.schema().words;
    edit::FormulaDraft d;
    for (auto& w : words_of(c.words, card)) {
      const auto* own = words.find(w.name);
      if (own == nullptr) d.words.push_back(std::move(w));
      else if (own->condition == w.condition && (own->is != w.is || own->of != w.of)) {
        out.notes.push_back(fmt::format("{}: the word {} was in {} already with a meaning of its own, the formula uses that one", f.block, w.name, project::kWordsFile));
      }
    }
    std::vector<std::string> functions;
    if (const auto at = marks.assembly().find(id)) {
      for (const auto u : marks.assembly().parts[*at].units) {
        if (marks.graph().units[u].kind == "function") functions.push_back(marks.graph().units[u].name);
      }
    }
    for (const auto& g : card.gives) {
      edit::GiveDraft give;
      give.claim = g.claim.str();
      give.inner = g.inner;
      for (const auto& e : g.evidence) {
        for (const auto& name : functions) {
          const auto last = name.find_last_of(":.");
          if (base::to_ident(last == std::string::npos ? name : name.substr(last + 1)) == e) give.evidence.push_back(name);
        }
      }
      d.gives.push_back(std::move(give));
    }
    const auto r = marks.write_formula(id, d);
    if (!r || !r->problems.empty()) {
      out.notes.push_back(fmt::format("{}: its formula was not written: {}", f.block, r ? base::join(r->problems, "; ") : r.error().message));
      return;
    }
    const auto dirs = marks.schema().project.dirs;  // every write makes another schema
    for (const auto& p : card.proofs) {
      if (auto w = marks.add_proof(fmt::format("{}.G{}", id, p.id), listed_name(f, dirs, p)); !w) out.notes.push_back(w.error().message);
    }
    for (const auto& g : card.gives) {
      if (const double kill = f.node->kill(f.variant, g.id); kill >= 0) {
        if (auto w = marks.set_kill(fmt::format("{}.G{}", id, g.id), kill, f.node->noticed(f.variant)); !w) out.notes.push_back(w.error().message);
      }
    }
  }

  // cmake/library.cmake: what the blocks of the library are linked with, or no such file.
  VoidResult link(const Schema& s) const {
    std::string text;
    for (const auto& b : s.blocks) {
      const auto from = b.from_shop();
      const auto* n = from ? c.find(from->node) : nullptr;
      if (n == nullptr) continue;
      const auto variant = variant_for(s.project, *n, from->lang, bases_named(*from));
      const auto links = n->links.find(variant);
      if (links == n->links.end()) continue;
      const auto target = analysis::cmake_target(b.id);
      const auto needs = n->install.find(variant);
      text += fmt::format("if(TARGET {})\n", target);
      for (const auto& l : links->second) {
        text += fmt::format("  find_package({0} QUIET)\n  if(NOT {0}_FOUND)\n    message(FATAL_ERROR \"the block {1} needs {0}{2}\")\n  endif()\n  target_link_libraries({3} PUBLIC {4})\n", l.package, b.id,
                            needs == n->install.end() ? "" : ": " + in_quotes(needs->second), target, base::join(l.targets, " "));
      }
      text += "endif()\n";
    }
    const auto at = root / "cmake" / "library.cmake";
    if (text.empty()) {
      std::error_code ec;
      fs::remove(at, ec);
      return {};
    }
    return base::write_file(at, "# Written by karkas when a block of the library comes: what these blocks are linked with (docs/adr/0104). Do not edit.\n" + text);
  }

  Result<Laid> run() {
    if (const auto r = fill_cards(root, c); !r) out.notes.push_back(r.error().message);
    auto s = project::load_schema(root);
    if (!s) return std::unexpected(s.error());
    std::vector<std::string> skeletons;
    const auto fresh = find(*s, skeletons);
    if (fresh.empty()) return std::move(out);
    for (const auto& path : skeletons) {
      std::error_code ec;
      fs::remove(root / path, ec);
    }
    std::set<std::string> blocks;
    for (const auto& f : fresh) {
      for (const auto& [path, text] : f.files) {
        if (auto w = base::write_file(root / path, text); !w) return std::unexpected(w.error());
        out.files.push_back(path);
      }
      clear(*s, f);
      if (auto w = name_part(*s, f); !w) return std::unexpected(w.error());
      out.blocks.push_back(f.block);
      blocks.insert(f.block);
    }

    s = project::load_schema(root);
    if (!s) return std::unexpected(s.error());
    if (auto w = link(*s); !w) return std::unexpected(w.error());
    analysis::CodeAnalyzer analyzer;
    analysis::IndexFacts facts;  // a node names nothing of others: its own files are enough
    facts.files = analysis::collect_code_files(*s);
    std::erase_if(facts.files, [&](const auto& f) { return !blocks.contains(f.block); });
    for (const auto& f : facts.files) {
      if (const auto text = base::read_file(root / f.path)) facts.facts[f.path] = analyzer.analyze(f, *text);
    }
    project::StateStore state(root);
    for (const auto& f : fresh) {
      if (f.language != "cpp" && !f.instead.empty()) (void)state.unfreeze_api(f.block);
      if (f.language != "cpp") continue;
      if (auto w = state.freeze_api(f.block, analysis::block_api_hash(facts.files, f.block)); !w) return std::unexpected(w.error());
    }
    auto graph = analysis::build_units(*s, facts);
    edit::Marks marks(std::move(*s), std::move(graph));
    for (const auto& f : fresh) formula(marks, f);
    return std::move(out);
  }
};

}  // namespace

Result<Laid> lay_code(const fs::path& root, const Catalogue& c) { return Layer{root, c, {}}.run(); }

std::string to_text(const Laid& l) {
  std::string out;
  if (!l.blocks.empty()) out = fmt::format("from the library: {}\n  {}\n", base::join(l.blocks, ", "), base::join(l.files, "\n  "));
  for (const auto& n : l.notes) out += "note: " + n + "\n";
  return out;
}

}  // namespace kk::shop
