#include "kk/shop/taking.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

#include "kk/analysis/code_files.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/lang.hpp"
#include "pieces.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

using project::Block;
using project::Schema;

namespace {

Result<const Node*> node_named(const Catalogue& c, const std::string& id) {
  if (const auto* n = c.find(id)) return n;
  const auto like = find_words(c, id);
  return fail("shop", fmt::format("there is no node '{}'{}", id, like.empty() ? "" : fmt::format(" ({}?)", like.front()->id)));
}

const Block* taken_already(const Schema& s, const std::string& node) {
  const auto it = std::ranges::find_if(s.blocks, [&](const Block& b) { return b.from_shop() && b.from_shop()->node == node; });
  return it == s.blocks.end() ? nullptr : &*it;
}

// Files that cannot stand beside those of the node: C++ finds a header, Python a module by its name alone.
std::optional<std::string> same_module(const Schema& s, const Node& n, const std::string& language) {
  if (language != "cpp" && language != "python") return std::nullopt;
  std::set<std::string> names;
  for (const auto& [path, text] : n.files_of(language)) {
    if (path.starts_with("api/") || (language == "python" && !path.starts_with("tests/"))) names.insert(fs::path(path).filename().generic_string());
  }
  for (const auto& f : analysis::collect_code_files(s)) {
    if (!f.skeleton && f.role != "test" && f.role != "mock" && names.contains(fs::path(f.path).filename().generic_string())) return f.path;
  }
  return std::nullopt;
}

// The language a node is taken in ("" = it has no code in any of them), or why it cannot be.
Result<std::string> settled_language(const Schema& s, const Node& n, const std::string& wanted) {
  const auto& lang = s.project.lang.value;
  if (base::to_lower(base::trim(lang)) == "notes") return fail("shop", "a project of notes has no code to take");
  const bool open = project::is_auto_lang(s.project);
  if (open && wanted.empty()) return fail("shop", "the project says lang auto: name the language of the code (python, javascript, cpp)");
  if (!open && !wanted.empty() && std::ranges::none_of(project::project_languages(s.project), [&](const auto* l) { return l->id == wanted; })) {
    return fail("shop", fmt::format("the project has no {} (lang {})", wanted, lang));
  }
  auto language = language_for(s.project, n, wanted);
  if (language.empty()) return language;
  if (project::is_page_project(s.project)) {
    if (const auto module = needs_node(n)) return fail("shop", fmt::format("{} needs {}, a page has none", n.id, *module));
  }
  if (const auto other = same_module(s, n, language)) {
    return fail("shop", fmt::format("{} has the name of a file of {}: {} finds them by the name alone, rename yours first", *other, n.id, language == "cpp" ? "an #include" : "an import"));
  }
  return language;
}

project::Scalar written(std::string value) {
  project::Scalar s;
  s.value = std::move(value);
  s.set = true;
  return s;
}

project::TextItem note(std::string text) {
  project::TextItem item;
  item.text = std::move(text);
  return item;
}

// The card of a node in this language, without its formula: that comes with the code it was written for.
Block card_of(const Schema& s, const Node& n, const std::string& id, const std::string& language) {
  Block b = project::without_formula(*n.block);
  b.id = id;
  const bool several = project::is_auto_lang(s.project) || project::project_languages(s.project).size() > 1;
  b.origin = written(fmt::format("shop:{}@{}{}", n.id, n.version, several && !language.empty() ? " lang=" + language : ""));
  if (!language.empty()) {
    b.ports = functions_of(n, language);
    if (const auto how = made_with(n, language); !how.empty()) b.notes.push_back(note("made with " + how));
    return b;
  }
  for (std::size_t i = 0; i < b.invs.size(); ++i) {  // whoever writes it writes these tests first
    std::vector<std::string> cases;
    for (const auto& p : n.block->proofs) {
      if (p.ref() == n.block->gives[i].ref()) cases.push_back(p.test);
    }
    b.invs[i].text += fmt::format(" (cases: {})", base::join(cases, "; "));
  }
  return b;
}

std::string as_diff(const Block& b) {
  std::string out;
  for (const auto& line : base::split(project::write_block(b), '\n')) out += "+ " + line + "\n";
  return out;
}

std::string call_line(const std::string& block, const Node& n) { return fmt::format("{}:{}", block, n.block->ports.front().name); }

// The nodes a kit takes at once, for whoever calls the kit; any other node is itself.
std::vector<const Node*> named_by(const Catalogue& c, const Node& n) {
  if (n.block) return {&n};
  std::vector<const Node*> out;
  for (const auto& id : n.takes) {
    if (const auto* t = c.find(id)) {
      for (const auto* x : named_by(c, *t)) out.push_back(x);
    }
  }
  return out;
}

struct Planner {
  const Schema& s;
  const Catalogue& c;
  const TakeOptions& o;
  TakePlan out;
  std::vector<std::pair<const Node*, Block>> cards;
  std::vector<std::pair<std::string, const Node*>> targets;  // what the users call

  Result<void> check() const {
    if (!o.into.empty()) {
      const auto* group = s.find(o.into);
      if (group == nullptr || group->kind != project::BlockKind::Group) return fail("shop", fmt::format("there is no group '{}'", o.into));
    }
    for (const auto& user : o.users) {
      const auto* b = s.find(user);
      if (b == nullptr || !b->has_code()) return fail("shop", fmt::format("there is no block '{}' that could call it", user));
    }
    if (!o.anyway && std::ranges::any_of(s.blocks, [](const Block& b) { return b.external(); })) {
      return fail("shop", "the project has code that was imported. A node in the place of code that works changes what the program does: that is for a person to decide (--anyway)");
    }
    return {};
  }

  Result<void> add(const Node& n, bool named) {
    if (const auto* there = taken_already(s, n.id)) {
      if (std::ranges::find(out.notes, there->id + " is there already") == out.notes.end()) out.notes.push_back(there->id + " is there already");
      return {};
    }
    if (std::ranges::any_of(cards, [&](const auto& x) { return x.first == &n; })) return {};
    const auto id = o.into.empty() ? n.id : o.into + "." + n.id;
    if (s.find(id) != nullptr) return fail("shop", fmt::format("{} is a block of the project already: take the node into another group", id));
    const auto language = settled_language(s, n, o.language);
    if (!language) {
      if (named || !needs_node(n) || !project::is_page_project(s.project)) return std::unexpected(language.error());
      out.notes.push_back(fmt::format("{} is left out: {}", n.id, language.error().message));
      return {};
    }
    if (language->empty()) {
      const auto wanted = o.language.empty() ? s.project.lang.value : o.language;
      out.notes.push_back(fmt::format("{} has no code in {}: its card says what it guarantees and by which cases, the agents write it", n.id, wanted));
    }
    cards.emplace_back(&n, card_of(s, n, id, *language));
    return {};
  }

  // A node has no locks: it belongs to the thread of the only one that calls it.
  void threads() {
    std::set<std::string> of_users;
    for (const auto& user : o.users) {
      if (const auto& t = s.find(user)->thread.value; !t.empty() && t != "any") of_users.insert(t);
    }
    if (of_users.size() == 1) {
      for (auto& [n, card] : cards) {
        if (card.thread.value != "any") card.thread = written(*of_users.begin());
      }
    } else if (of_users.size() > 1) {
      out.notes.push_back(fmt::format("the blocks that call it run on the threads {}, a node has no locks: say how they meet (via=)", base::join(std::vector(of_users.begin(), of_users.end()), ", ")));
    }
  }

  void links() {
    std::string calls;
    for (const auto& [block, n] : targets) calls += "+ call    " + call_line(block, *n) + "\n";
    if (calls.empty()) return;
    for (const auto& user : o.users) out.diff += "~ @block " + user + "\n" + calls;
    if (!s.blocks.empty() && std::ranges::any_of(s.blocks, [](const Block& b) { return b.kind == project::BlockKind::Entry; })) return;
    const auto free = [&](const char* id) { return s.find(id) == nullptr && std::ranges::none_of(cards, [&](const auto& x) { return x.second.id == id; }); };
    const std::string entry = free("app") ? "app" : "start";
    out.diff += "+ @block " + entry + "\n+ purpose starts the program\n+ kind    entry\n+ thread  main\n" + calls;
    out.blocks.push_back(entry);
  }

  Result<TakePlan> run(const std::vector<std::string>& wanted) {
    if (wanted.empty()) return fail("shop", "no node was named");
    if (auto r = check(); !r) return std::unexpected(r.error());
    for (const auto& id : wanted) {
      const auto n = node_named(c, id);
      if (!n) return std::unexpected(n.error());
      for (const auto* x : with_taken(c, **n)) {
        if (auto r = add(*x, x == *n); !r) return std::unexpected(r.error());
      }
    }
    if (cards.empty()) {
      std::vector<std::string> there;
      for (const auto& id : wanted) {
        if (const auto* b = taken_already(s, id)) there.push_back(b->id);
      }
      return fail("shop", there.empty() ? base::join(out.notes, "; ") : "the project has it already: " + base::join(there, ", "));
    }
    for (const auto& id : wanted) {
      for (const auto* n : named_by(c, *c.find(id))) {
        const auto* there = taken_already(s, n->id);
        const auto it = std::ranges::find(cards, n, [](const auto& x) { return x.first; });
        if (there == nullptr && it == cards.end()) continue;  // left out
        const std::pair target(there != nullptr ? there->id : it->second.id, n);
        if (std::ranges::find(targets, target) == targets.end()) targets.push_back(target);
      }
    }
    threads();
    for (const auto& [n, card] : cards) {
      out.diff += as_diff(card);
      out.blocks.push_back(card.id);
    }
    links();
    return std::move(out);
  }
};

std::string first_words(std::string_view line) { return std::string(base::trim(line)); }

}  // namespace

Result<TakePlan> plan_take(const Schema& s, const Catalogue& c, const std::vector<std::string>& nodes, const TakeOptions& o) { return Planner{s, c, o, {}, {}, {}}.run(nodes); }

Result<Block> fill_card(const Schema& s, const Catalogue& c, Block card) {
  const auto from = card.from_shop();
  if (!from) return card;
  if (const auto* now = s.find(card.id); now != nullptr && now->from_shop() && now->from_shop()->node == from->node) return card;  // the project's own by now
  const auto named = node_named(c, from->node);
  if (!named) return std::unexpected(named.error());
  const auto& n = **named;
  if (!n.block) return fail("shop", fmt::format("{} is a kit, a card takes one of its nodes: {}", n.id, base::join(n.takes, ", ")));
  if (from->version != 0 && from->version != n.version) return fail("shop", fmt::format("the shop has version {} of {}", n.version, n.id));
  if (const auto* there = taken_already(s, n.id)) return fail("shop", fmt::format("the project has {} already: {}, link to it", n.id, there->id));
  const auto language = settled_language(s, n, from->lang);
  if (!language) return std::unexpected(language.error());
  auto full = card_of(s, n, card.id, *language);

  const auto only = [&](const std::string& what) { return fail("shop", fmt::format("{}. What {} does is fixed: without the line origin it is a block of your own", what, n.id)); };
  if (!card.uses.empty() || !card.calls.empty() || !card.states.empty()) return only("a node has no links, what it needs is handed to it");
  for (const auto& p : card.ports) {
    if (p.dir != project::PortDir::Fn) return only(fmt::format("a node has functions and no ports: {} {}", project::to_string(p.dir), p.name));
    if (full.port(p.name) != nullptr) continue;
    std::vector<std::string> names;
    for (const auto& x : full.ports) names.push_back(x.name);
    return only(fmt::format("{} has no function {}: {}", n.id, p.name, base::join(names, ", ")));
  }
  for (const auto& i : card.invs) {
    if (std::ranges::none_of(full.invs, [&](const auto& x) { return x.text.starts_with(i.text); })) return only(fmt::format("{} does not guarantee '{}'", n.id, i.text));
  }
  if (card.purpose.set) full.purpose = card.purpose;
  if (card.thread.set) full.thread = card.thread;
  if (card.kind == project::BlockKind::Shared) {
    full.kind = card.kind;
    full.kind_text = card.kind_text;
  }
  for (auto& x : card.notes) {  // what the project says of it goes first, a card has room for three
    if (full.notes.size() < 3) full.notes.push_back(std::move(x));
  }
  full.file = std::move(card.file);
  return full;
}

Result<std::string> fill_change(const Schema& s, const Catalogue& c, std::string_view diff) {
  const auto lines = edit::parse_diff(diff);
  if (!lines) return std::string(diff);  // whoever proposes it says what is wrong
  struct Piece {
    std::string id;
    bool fresh = false, from_shop = false;
    std::vector<project::DiffLine> lines;  // with the line @block
  };
  std::vector<Piece> pieces;
  for (const auto& l : *lines) {
    const auto text = first_words(l.text);
    if (text.starts_with("@block ") || pieces.empty()) pieces.push_back({text.starts_with("@block ") ? std::string(base::trim(std::string_view(text).substr(7))) : "", l.op == '+', false, {}});
    pieces.back().lines.push_back(l);
    if (l.op == '+' && base::split_ws(text).front() == "origin") pieces.back().from_shop = true;
  }
  if (std::ranges::none_of(pieces, &Piece::from_shop)) return std::string(diff);
  std::string out;
  for (const auto& p : pieces) {
    if (!p.from_shop) {
      for (const auto& l : p.lines) out += fmt::format("{} {}\n", l.op, l.text);
      continue;
    }
    if (!p.fresh) return fail("shop", fmt::format("{}: only a new block comes from the shop (+ @block, + origin shop:...)", p.id));
    std::string text;
    for (const auto& l : p.lines) text += l.text + "\n";
    auto card = project::parse_block_text(text, p.id);
    if (!card) return std::unexpected(card.error());
    auto full = fill_card(s, c, std::move(*card));
    if (!full) return fail(full.error().code, p.id + ": " + full.error().message);
    out += as_diff(*full);
  }
  return out;
}

}  // namespace kk::shop
