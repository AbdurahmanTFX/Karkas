#include "kk/project/validate.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <set>

#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/page.hpp"
#include "kk/project/schema.hpp"
#include "languages.hpp"

namespace kk::project {

namespace {

struct Checker {
  const Schema& s;
  std::vector<Issue> out;

  void add(std::string code, char sev, const Block* b, std::string msg, int line, int col) {
    SourceLoc loc;
    if (b != nullptr) loc = SourceLoc{b->file, line, col};
    out.push_back(Issue{std::move(code), sev, b != nullptr ? b->id : "", std::move(msg), std::move(loc)});
  }

  static bool kind_allowed(std::string_view kinds, const Block& b) {
    if (kinds.empty() || !b.kind) return true;
    for (const auto& k : base::split(kinds, ',')) {
      if (k == to_string(*b.kind)) return true;
    }
    return false;
  }

  void e08(const Block& b, std::string_view directive, int line, int col) {
    const auto* spec = find_directive("block", directive);
    if (spec == nullptr || kind_allowed(spec->kinds, b)) return;
    add("E08", 'E', &b, fmt::format("'{}' is not allowed in a {} block", directive, b.kind_name()), line, col);
  }

  // The dictionary and the formulas of the cards (docs/adr/0095); what a card names of another card is looked up here.
  void formulas() {
    for (const auto& i : check_words(s.words)) {
      out.push_back(Issue{i.code, i.severity, "", i.message, SourceLoc{std::string(kWordsFile), i.line, std::max(1, i.col)}});
    }
    for (const auto& b : s.blocks) {
      if (!b.has_formula()) continue;
      for (const auto& i : check_formula(s.words, b)) add(i.code, i.severity, &b, i.message, i.line, i.col);
      auto other = [&](const std::string& who, const ClaimRef& ref, int line, int col) {
        const auto* to = s.find(ref.block);
        if (to == nullptr || !to->has_code()) {
          add("G07", 'E', &b, fmt::format("{} names {}, and there is no block {} with code", who, ref.str(), ref.block), line, col);
        } else if (std::ranges::none_of(to->gives, [&](const Give& g) { return g.part == ref.part && g.id == ref.id; })) {
          add("G23", 'W', &b, fmt::format("{} is met by {}, which is not on that card any more", who, ref.str()), line, col);
        }
      };
      for (const auto& n : b.needs) {
        if (n.by.empty() || n.by == "outside") continue;
        if (const auto ref = parse_claim_ref(n.by); ref && !ref->block.empty()) {
          other(n.ref(), *ref, n.line, n.col);
        } else if (const auto* to = ref ? &b : s.find(n.by); to == nullptr || !to->has_code()) {
          add("G07", 'E', &b, fmt::format("{} names {}, and there is no such block with code", n.ref(), n.by), n.line, n.col);
        }
      }
      for (const auto& g : b.gives) {
        if (g.rely.empty()) continue;
        const auto r = parse_rely(g.rely, g.part);
        if (!r) continue;  // said by check_formula
        for (const auto& ref : r->refs()) {
          if (!ref.block.empty()) other(g.ref(), ref, g.line, g.col);
        }
      }
    }
  }

  // A notes project (docs/adr/0038): topics and notes, their titles, the [[links]] of the texts; none
  // of the checks of code (entry, ports, threads, guarantees, sizes of groups).
  void run_notes() {
    for (const auto& b : s.blocks) {
      if (!b.purpose.set) add("E02", 'E', &b, "missing title (purpose)", b.line, 1);
      if (!b.kind) add("E02", 'E', &b, "missing kind", b.line, 1);
      if (b.kind && *b.kind != BlockKind::Group && *b.kind != BlockKind::Leaf) {
        add("E10", 'E', &b, fmt::format("a notes project holds topics (group) and notes (leaf), not {}", b.kind_name()),
            b.kind_text.line, b.kind_text.col);
      }
      if (b.kind == BlockKind::Leaf && !b.children.empty()) {
        add("E06", 'E', &b, fmt::format("a note must not hold other blocks (found {})", b.children.front()), b.kind_text.line,
            b.kind_text.col);
      }
      // W08: a [[link]] that names no block, or several; a Markdown link to a file that is no note.
      for (const auto& r : b.refs) {
        if (r.matches == 1) continue;
        std::string msg = !r.path.empty()    ? fmt::format("the link ({}) names no note: {} is not a note's file", r.name, r.path)
                          : r.matches == 0 ? fmt::format("[[{}]] names no note", r.name)
                                           : fmt::format("[[{}]] names {} notes: write the id (topic.note)", r.name, r.matches);
        out.push_back(Issue{"W08", 'W', b.id, std::move(msg), SourceLoc{note_file(b), r.line, 1}});
      }
      // W09: an image whose file is not there (docs/adr/0041).
      for (const auto& im : b.media) {
        if (!im.file.empty()) continue;
        out.push_back(Issue{"W09", 'W', b.id, fmt::format("image {} not found", im.wiki ? "![[" + im.src + "]]" : im.src),
                            SourceLoc{note_file(b), im.line, 1}});
      }
    }
    files();
  }

  void run() {
    if (is_notes_project(s.project)) {
      run_notes();
      return;
    }
    std::size_t entries = 0;
    for (const auto& b : s.blocks) {
      // E02
      if (!b.purpose.set) add("E02", 'E', &b, "missing purpose", b.line, 1);
      if (!b.kind) add("E02", 'E', &b, "missing kind", b.line, 1);
      if (b.kind == BlockKind::Entry) ++entries;
      // E06 (tree shape)
      if (b.kind == BlockKind::Group && b.children.empty()) {
        add("E06", 'E', &b, "group has no children", b.kind_text.line, b.kind_text.col);
      }
      if (b.has_code() && !b.children.empty()) {
        add("E06", 'E', &b, fmt::format("{} block must not have children (found {})", b.kind_name(), b.children.front()),
            b.kind_text.line, b.kind_text.col);
      }
      // E08 (directive allowed for this kind)
      if (b.thread.set) e08(b, "thread", b.thread.line, b.thread.col);
      if (b.est.set) e08(b, "est", b.est.line, b.est.col);
      if (b.origin.set) e08(b, "origin", b.origin.line, b.origin.col);
      for (const auto& p : b.ports) e08(b, to_string(p.dir), p.line, p.col);
      for (const auto& c : b.calls) e08(b, "call", c.line, c.col);
      for (const auto& u : b.uses) e08(b, "use", u.line, u.col);
      for (const auto& f : b.files) e08(b, "files", f.line, f.col);
      if (b.box_text.set) e08(b, "box", b.box_text.line, b.box_text.col);
      if (b.border) e08(b, "border", b.border->line, b.border->col);
      for (const auto& st : b.states) e08(b, "state", st.line, st.col);
      for (const auto& i : b.invs) e08(b, "inv", i.line, i.col);
      for (const auto& h : b.hist) e08(b, "hist", h.line, 1);
      for (const auto& a : b.areas) e08(b, "area", a.line, a.col);
      for (const auto& p : b.parts) e08(b, "part", p.line, p.col);
      for (const auto& g : b.gives) e08(b, "give", g.line, g.col);
      for (const auto& n : b.needs) e08(b, "need", n.line, n.col);
      for (const auto& p : b.proofs) e08(b, "proof", p.line, p.col);
      // E07
      std::set<std::string> names;
      for (const auto& p : b.ports) {
        if (!names.insert(p.name).second) {
          add("E07", 'E', &b, fmt::format("duplicate port name '{}'", p.name), p.line, p.col);
        }
      }
      refs(b);
      // W02
      for (const auto& st : b.states) {
        add("W02", 'W', &b, fmt::format("shared mutable state '{}' with {} (risk)", st.name, st.with), st.line, st.col);
      }
      // W03
      const auto closed = [&](const std::string& id) { const auto* c = s.find(id); return c != nullptr && c->box == Box::Closed; };  // a list of libraries
      if (b.kind == BlockKind::Group && b.children.size() > 9 && !std::ranges::all_of(b.children, closed)) {
        add("W03", 'W', &b, fmt::format("group has {} children (more than 9)", b.children.size()), b.line, 1);
      }
      if (b.depth > 5) add("W03", 'W', &b, fmt::format("depth {} is more than 5", b.depth), b.line, 1);
      // W04
      if (b.purpose.set) {
        if (b.purpose.value.size() > 100) {
          add("W04", 'W', &b, fmt::format("purpose is {} characters long (more than 100)", b.purpose.value.size()),
              b.purpose.line, b.purpose.col);
        }
      }
      // W06 (imported code has no invariants written yet; they come later, from people)
      if (b.kind == BlockKind::Leaf && b.invs.empty() && !b.external()) add("W06", 'W', &b, "leaf has no inv", b.line, 1);
    }
    formulas();
    const bool uncut = std::ranges::any_of(s.blocks, [](const Block& b) { return b.box == Box::Open; });  // where the program starts lies in it
    if (!s.blocks.empty() && entries != 1 && !(uncut && entries == 0)) {
      out.push_back(Issue{"E06", 'E', "", fmt::format("project must have exactly one entry block, found {}", entries),
                          SourceLoc{"project.ksl", s.project.line, 1}});
    }
    // W01: thread crossing without via=
    for (const auto& l : s.links()) {
      if (l.kind == LinkKind::Use || !l.crosses_threads() || !l.via.empty()) continue;
      const Block* b = s.find(l.declared_in);
      add("W01", 'W', b,
          fmt::format("{} link {} -> {} crosses threads {} -> {} without via=", to_string(l.kind), l.src_block,
                      l.dst_block, l.thread_src, l.thread_dst),
          l.line, 1);
    }
    files();
    boxes();
    call_cycles();
    shapes();
    doubles();
    languages();
  }

  // W14: data one block makes and a third one gets, in a language without declared types: its keys stand on no card, and the two
  // agents, who never see each other's code, each invent their own (docs/adr/0091).
  void shapes() {
    if (!shapes_on_cards(s.project)) return;
    std::set<std::string> said;
    for (const auto& b : s.blocks) {
      for (const auto& h : handed_data(s, b)) {
        const auto* source = s.find(h.source);
        if (source->external() || b.external() || !shape_notes(*source, h).empty() || !shape_notes(b, h).empty() || !said.insert(h.source + ":" + h.source_fn).second) continue;
        const auto* port = source->port(h.source_fn);
        add("W14", 'W', source,
            fmt::format("{} gets its {} from {}(), and no note says what is in it: note {}: {{ key, key }}", b.id, h.param, h.source_fn, h.source_fn),
            port != nullptr ? port->line : source->line, 1);
      }
    }
  }

  // W16: which of the languages of the project a block is in, no starter file can be written before that is known (docs/adr/0120).
  void languages() {
    if (is_auto_lang(s.project)) return;
    const auto langs = project_languages(s.project);
    const auto among = [&](const std::string& id) { return std::ranges::any_of(langs, [&](const Language* l) { return l->id == id; }); };
    for (const auto& b : s.blocks) {
      if (!b.lang.set) continue;
      if (project_has_cpp(s.project) && b.lang.value != "cpp") {
        add("W16", 'W', &b, fmt::format("lang {} changes nothing here: in a project with C/C++ every block has api/ and impl/ and is built as C++", b.lang.value), b.lang.line, b.lang.col);
      } else if (!among(b.lang.value)) {
        add("W16", 'W', &b, fmt::format("the project has no {}: add it to the line lang of project.ksl", b.lang.value), b.lang.line, b.lang.col);
      }
    }
    if (langs.size() < 2 || !flat_blocks(s.project)) return;
    const auto known = languages_of(s);
    std::set<std::string> open;
    for (const auto& b : s.blocks) {
      if (b.has_code() && !b.external() && !known.contains(b.id) && !is_style_block(s.project, b, s.root)) open.insert(b.id);
    }
    std::vector<std::string> names;
    for (const auto* l : langs) names.push_back(l->id);
    std::set<std::string> said;
    for (const auto& id : open) {
      const auto* at = s.find(id);
      for (const auto* up = s.find(at->parent); up != nullptr; up = s.find(up->parent)) {  // once for a group nothing is known of
        if (std::ranges::any_of(s.blocks, [&](const Block& b) { return b.has_code() && Schema::is_under(up->id, b.id) && !open.contains(b.id); })) break;
        at = up;
      }
      if (!said.insert(at->id).second) continue;
      add("W16", 'W', at, fmt::format("{}? No link and no file tells the language of {}: a line lang on its card does", base::join(names, " or "),
                                      at->kind == BlockKind::Group ? "the blocks inside" : "this block"), at->line, 1);
    }
  }

  // W15: one block of the library stands in the project twice: two copies of the same code to look after (docs/adr/0112).
  void doubles() {
    std::map<std::string, const Block*> first;
    for (const auto& b : s.blocks) {
      const auto from = b.from_shop();
      if (!from) continue;
      const auto [it, fresh] = first.emplace(from->node, &b);
      if (!fresh) add("W15", 'W', &b, fmt::format("{} is the block {} of the library too: one is enough, whoever calls this one can call that", it->second->id, from->node), b.line, 1);
    }
  }

  void refs(const Block& b) {
    for (const auto& p : b.ports) {
      if (p.dir != PortDir::In || !p.from) continue;
      const Block* t = s.find(p.from->block);
      if (t == nullptr) {
        add("E03", 'E', &b, fmt::format("from= refers to unknown block '{}'", p.from->block), p.line, p.col);
        continue;
      }
      const Port* tp = t->port(p.from->port);
      if (tp == nullptr) {
        add("E03", 'E', &b, fmt::format("block '{}' has no port '{}'", t->id, p.from->port), p.line, p.col);
      } else if (tp->dir != PortDir::Out) {
        add("E04", 'E', &b,
            fmt::format("{} link needs an out port, but {} is '{}'", to_string(p.link), p.from->str(),
                        to_string(tp->dir)),
            p.line, p.col);
      }
    }
    for (const auto& c : b.calls) {
      const Block* t = s.find(c.target.block);
      if (t == nullptr) {
        add("E03", 'E', &b, fmt::format("call refers to unknown block '{}'", c.target.block), c.line, c.col);
        continue;
      }
      const Port* tp = t->port(c.target.port);
      if (tp == nullptr && t->box != Box::None) continue;  // its card names none of its functions (docs/adr/0124)
      if (tp == nullptr) {
        add("E03", 'E', &b, fmt::format("block '{}' has no port '{}'", t->id, c.target.port), c.line, c.col);
      } else if (tp->dir != PortDir::Fn) {
        add("E05", 'E', &b, fmt::format("call target {} is '{}', not fn", c.target.str(), to_string(tp->dir)),
            c.line, c.col);
      }
    }
    for (const auto& u : b.uses) {
      const Block* t = s.find(u.target);
      if (t == nullptr) {
        add("E03", 'E', &b, fmt::format("use refers to unknown block '{}'", u.target), u.line, u.col);
      } else if (t->kind != BlockKind::Shared && !t->external()) {
        // Imported code (files) often includes another module only for its types: such a
        // "use" of a non-shared imported block is allowed (docs/adr/0009).
        add("E03", 'E', &b, fmt::format("use target '{}' is a {} block, not shared", u.target, t->kind_name()),
            u.line, u.col);
      }
    }
    for (const auto& st : b.states) {
      if (s.find(st.with) == nullptr) {
        add("E03", 'E', &b, fmt::format("state with= refers to unknown block '{}'", st.with), st.line, st.col);
      }
    }
  }

  // E09: files of imported blocks are claimed once and stay outside other blocks' folders.
  // W07: a listed file that does not exist yet. Schema first: a new block may name the files it
  // will be written in; it stays in design until they exist (docs/adr/0016).
  void files() {
    std::map<std::string, const Block*> owner;
    for (const auto& b : s.blocks) {
      for (const auto& f : b.files) {
        for (const auto& p : f.paths) {
          std::error_code ec;
          const bool folder = p.ends_with('/');
          if (folder && b.box == Box::None) {
            add("E09", 'E', &b, fmt::format("files: '{}' is a folder: name its files, or say 'box open' or 'box closed' for code nobody has cut yet", p), f.line, f.col);
            continue;
          }
          if (!s.root.empty() && !(folder ? std::filesystem::is_directory(s.root / p, ec) : std::filesystem::is_regular_file(s.root / p, ec))) {
            add("W07", 'W', &b, fmt::format("files: '{}' does not exist yet", p), f.line, f.col);
          }
          if (auto [it, fresh] = owner.emplace(p, &b); !fresh) {
            add("E09", 'E', &b, fmt::format("files: '{}' already belongs to {}", p, it->second->id), f.line, f.col);
          }
          for (const auto& x : s.blocks) {
            if (&x != &b && x.has_code() && !x.dir.empty() && p.starts_with(x.dir + "/")) {
              add("E09", 'E', &b, fmt::format("files: '{}' is inside the folder of block {}", p, x.id), f.line, f.col);
            }
          }
        }
      }
    }
  }

  // E09, W17: a box has a folder, and one open box holds all that is not cut yet (docs/adr/0124).
  void boxes() {
    const Block* open = nullptr;
    for (const auto& b : s.blocks) {
      if (b.box == Box::None) continue;
      if (b.files.empty() && b.kind == BlockKind::Leaf) add("E09", 'E', &b, "a box needs the folder of its code: files ./ or files libs/x/", b.box_text.line, b.box_text.col);
      if (b.box != Box::Open || b.files.empty()) continue;
      if (open != nullptr) add("W17", 'W', &b, fmt::format("{} is an open box too: one is enough, files ./ takes all that no other card has", open->id), b.box_text.line, b.box_text.col);
      else open = &b;
    }
  }

  // W05: cycles of call links (Tarjan SCC).
  void call_cycles() {
    std::map<std::string, std::vector<std::string>> g;
    std::map<std::string, int> line_of;
    for (const auto& l : s.links()) {
      const auto* to = s.find(l.dst_block);
      if (l.kind != LinkKind::Call || to == nullptr || to->box != Box::None) continue;  // what was cut out of a box calls it nearly always, and is called by it
      g[l.src_block].push_back(l.dst_block);
      g[l.dst_block];
    }
    std::map<std::string, int> index;
    std::map<std::string, int> low;
    std::set<std::string> on_stack;
    std::vector<std::string> stack;
    int counter = 0;
    std::function<void(const std::string&)> strong = [&](const std::string& v) {
      index[v] = low[v] = counter++;
      stack.push_back(v);
      on_stack.insert(v);
      for (const auto& w : g[v]) {
        if (!index.contains(w)) {
          strong(w);
          low[v] = std::min(low[v], low[w]);
        } else if (on_stack.contains(w)) {
          low[v] = std::min(low[v], index[w]);
        }
      }
      if (low[v] == index[v]) {
        std::vector<std::string> comp;
        std::string w;
        do {
          w = stack.back();
          stack.pop_back();
          on_stack.erase(w);
          comp.push_back(w);
        } while (w != v);
        bool self = std::find(g[v].begin(), g[v].end(), v) != g[v].end();
        // Pieces of one old code call each other as it did (docs/adr/0124); a circle with a block that was designed is told.
        const bool pieces = std::ranges::all_of(comp, [&](const std::string& id) { return s.find(id)->border.has_value(); });
        if ((comp.size() > 1 || self) && !pieces) {
          std::sort(comp.begin(), comp.end());
          const Block* b = s.find(comp.front());
          add("W05", 'W', b, fmt::format("call cycle between {}", base::join(comp, ", ")), b != nullptr ? b->line : 0, 1);
        }
      }
    };
    for (const auto& [v, _] : g) {
      if (!index.contains(v)) strong(v);
    }
  }
};

}  // namespace

std::vector<Issue> validate(const Schema& schema) {
  Checker c{schema, {}};
  c.run();
  return std::move(c.out);
}

std::vector<Issue> check_schema(const Schema& schema) {
  std::vector<Issue> all = schema.issues;
  auto v = validate(schema);
  all.insert(all.end(), v.begin(), v.end());
  std::stable_sort(all.begin(), all.end(), [](const Issue& a, const Issue& b) {
    return std::tie(a.loc.file, a.loc.line, a.loc.col, a.code) < std::tie(b.loc.file, b.loc.line, b.loc.col, b.code);
  });
  return all;
}

bool is_empty_group(const Issue& i) { return i.code == "E06" && base::contains(i.message, "no children"); }

}  // namespace kk::project
