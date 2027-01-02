#include "kk/shop/taking.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/lang.hpp"
#include "pieces.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

using project::Block;
using project::Schema;

namespace {

const Block* taken_already(const Schema& s, const std::string& node, const std::string& but = {}) {
  const auto it = std::ranges::find_if(s.blocks, [&](const Block& b) { return b.id != but && b.from_shop() && b.from_shop()->node == node; });
  return it == s.blocks.end() ? nullptr : &*it;
}

struct Named : project::ShopOrigin {
  std::string block;  // that names it
};
using Given = std::map<std::string, Named>;  // what cards say of the nodes they name

// What works together is in one language: the first of the project that all of these have code in, or were taken in already; one with
// code on a wanted base goes first. "": there is none, or nothing to choose.
std::string common_language(const Schema& s, const std::vector<const Node*>& nodes, const std::vector<std::string>& bases, const Given& given = {}) {
  const auto languages = project::project_languages(s.project);
  if (project::is_auto_lang(s.project) || languages.size() < 2) return {};
  const auto has = [](const Node& n, const auto* l, const std::string& base) {
    return base.empty() ? std::ranges::contains(n.languages(), l->id) : std::ranges::contains(n.variants(), fmt::format("{}.{}", l->id, base));
  };
  const auto fits = [&](const auto* l) {
    return std::ranges::all_of(nodes, [&](const Node* n) {
      const auto it = given.find(n->id);
      const auto* there = taken_already(s, n->id);
      const project::ShopOrigin from = it != given.end() ? static_cast<const project::ShopOrigin&>(it->second) : there != nullptr ? *there->from_shop() : project::ShopOrigin{};
      return from.lang.empty() ? has(*n, l, from.base) : from.lang == l->id;
    });
  };
  const auto stands = [&](const auto* l) {
    return fits(l) && std::ranges::any_of(nodes, [&](const Node* n) { return std::ranges::any_of(bases, [&](const auto& b) { return has(*n, l, b); }); });
  };
  auto it = std::ranges::find_if(languages, stands);
  if (it == languages.end()) it = std::ranges::find_if(languages, fits);
  return it == languages.end() ? std::string() : (*it)->id;
}

// The language for a card that names none: that of what is named beside it, or is there, and works with it.
std::string language_beside(const Schema& s, const Catalogue& c, const Node& n, const Given& named) {
  for (const auto& [id, from] : named) {
    const auto* root = c.find(id);
    if (root == nullptr) continue;
    auto together = with_taken(c, *root);
    if (!std::ranges::contains(together, &n)) continue;
    std::erase_if(together, [&](const Node* x) { return !named.contains(x->id) && taken_already(s, x->id) == nullptr; });
    if (together.size() > 1) return common_language(s, together, {}, named);
  }
  return {};
}

// Files that cannot stand beside those of the node: C++ finds a header, Python a module by its name alone.
std::optional<std::string> same_module(const Schema& s, const Node& n, const std::string& variant, const std::string& own) {
  const auto language = language_of(variant);
  if (language != "cpp" && language != "python") return std::nullopt;
  std::set<std::string> names;
  for (const auto& [path, text] : n.files_of(variant)) {
    if (path.starts_with("api/") || (language == "python" && !path.starts_with("tests/"))) names.insert(fs::path(path).filename().generic_string());
  }
  for (const auto& f : analysis::collect_code_files(s)) {
    if (!f.skeleton && f.block != own && f.role != "test" && f.role != "mock" && names.contains(fs::path(f.path).filename().generic_string())) return f.path;
  }
  return std::nullopt;
}

// The variant a node is taken in ("" = it has no code in any language of the project), or why it cannot be. `own` is the block it stands
// in already.
Result<std::string> settled_variant(const Schema& s, const Node& n, const std::string& wanted, const std::vector<std::string>& bases, const std::string& own = {}) {
  const auto& lang = s.project.lang.value;
  if (base::to_lower(base::trim(lang)) == "notes") return fail("shop", "a project of notes has no code to take");
  const bool open = project::is_auto_lang(s.project);
  if (open && wanted.empty()) return fail("shop", "the project says lang auto: name the language of the code (python, javascript, cpp)");
  if (!open && !wanted.empty() && std::ranges::none_of(project::project_languages(s.project), [&](const auto* l) { return l->id == wanted; })) {
    return fail("shop", fmt::format("the project has no {} (lang {})", wanted, lang));
  }
  auto variant = variant_for(s.project, n, wanted, bases);
  if (variant.empty()) return variant;
  if (project::is_page_project(s.project) && (!s.project.mixed_page || language_of(variant) == "javascript")) {
    if (const auto module = needs_node(n, variant)) return fail("shop", fmt::format("{} needs {}, a page has none", n.id, *module));
  }
  if (const auto other = same_module(s, n, variant, own)) {
    return fail("shop", fmt::format("{} has the name of a file of {}: {} finds them by the name alone, rename yours first", *other, n.id, language_of(variant) == "cpp" ? "an #include" : "an import"));
  }
  return variant;
}

// The first file of code in the folder of this block, which need not be one of the project yet; a skeleton is none.
std::optional<std::string> written_code(const Schema& s, const std::string& id) {
  Schema only;
  only.root = s.root;
  only.project = s.project;
  Block b;
  b.id = id;
  b.kind = project::BlockKind::Leaf;
  b.dir = base::rel_str(s.root, s.block_dir(id));
  only.blocks.push_back(std::move(b));
  const auto files = analysis::collect_code_files(only);
  const auto code = std::ranges::find_if(files, [&](const auto& f) { return f.block == id && !f.skeleton && f.lines > 0; });
  return code == files.end() ? std::nullopt : std::optional(code->path);
}

// Code in the folder of a new block that is not the library's: nothing is laid over it, so nothing is taken there.
Result<void> free_place(const Schema& s, const std::string& id, const Node& n, const std::string& variant) {
  const auto code = variant.empty() ? std::nullopt : written_code(s, id);
  if (!code || !untouched_variant(s, id, n).empty()) return {};
  return fail("shop", fmt::format("{} is there already and is not of the library: move it away, or take {} into another group", *code, n.id));
}

// Why no other variant may come in the place of the code a block has.
std::string not_replaced(const Schema& s, const Block& b, const Node& n, const std::string& variant) {
  if (const auto from = *b.from_shop(); from.version != 0 && from.version != n.version) {
    return fmt::format("{}: the project has version {} of it and the library {}: karkas shop renew {} brings that first", b.id, from.version, n.version, b.id);
  }
  for (const auto& [path, text] : files_in(s, b.id, n, variant)) {
    if (same_as_given(s, path, text)) continue;
    std::error_code ec;
    return fmt::format("{}: {} {}. Its code belongs to the project now, nothing replaces it", b.id, path, fs::exists(s.root / path, ec) ? "was changed since it was taken" : "is gone");
  }
  return b.id + ": its code was written in this project, nothing replaces it";
}

// "sqlite", or what the variants of these nodes stand on in the languages of the project, for a message.
std::string bases_of(const Schema& s, const std::vector<const Node*>& nodes) {
  const auto languages = project::project_languages(s.project);
  std::set<std::string> out;
  for (const auto* n : nodes) {
    for (const auto& v : n->variants()) {
      const bool ours = project::is_auto_lang(s.project) || std::ranges::any_of(languages, [&](const auto* l) { return l->id == language_of(v); });
      if (ours && !base_of(v).empty()) out.insert(base_of(v));
    }
  }
  return base::join(std::vector(out.begin(), out.end()), ", ");
}

bool has_imported_code(const Schema& s) { return std::ranges::any_of(s.blocks, [](const Block& b) { return b.external(); }); }

// The card of a block of the library, `was` as it was given, with the lines of another variant or version; what the project wrote there stays.
std::string changed_card(const Block& b, const std::string& was_card, const std::string& will_card) {
  const auto now = base::split(plain_card(b), '\n'), was = base::split(was_card, '\n'), will = base::split(will_card, '\n');
  const auto origin = [](const std::string& l) { return l.starts_with("origin "); };
  std::string out = "~ @block " + b.id + "\n";
  for (const auto& l : now) {
    if (origin(l) || (std::ranges::contains(was, l) && !std::ranges::contains(will, l))) out += "- " + l + "\n";
  }
  for (const auto& l : will) {
    if (origin(l) || (!std::ranges::contains(was, l) && !std::ranges::contains(now, l))) out += "+ " + l + "\n";
  }
  return out;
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

std::set<std::string> paths_of(const std::map<std::string, std::string>& files) {
  std::set<std::string> out;
  for (const auto& [path, text] : files) out.insert(path);
  return out;
}

struct Planner {
  const Schema& s;
  const Catalogue& c;
  const TakeOptions& o;
  TakePlan out;
  std::vector<std::pair<const Node*, Block>> cards;
  std::vector<std::pair<std::string, const Node*>> targets;  // what the users call
  std::vector<std::string> own_code;                         // nodes that stand on nothing else
  std::set<std::string> stood_on;                            // the bases of the others
  std::string language;                                      // "": each comes in the first one it has code in
  std::vector<const Node*> together, asked;                  // all that comes, and those of it that were named

  Result<void> check() const {
    if (!o.into.empty()) {
      const auto* group = s.find(o.into);
      if (group == nullptr || group->kind != project::BlockKind::Group) return fail("shop", fmt::format("there is no group '{}'", o.into));
    }
    for (const auto& user : o.users) {
      const auto* b = s.find(user);
      if (b == nullptr || !b->has_code()) return fail("shop", fmt::format("there is no block '{}' that could call it", user));
    }
    if (!o.anyway && has_imported_code(s)) {
      return fail("shop", "the project has code that was imported. A node in the place of code that works changes what the program does: that is for a person to decide (--anyway)");
    }
    return {};
  }

  void say_needs(const Node& n, const std::string& variant) {
    if (const auto needs = needs_of(n, variant); !needs.empty()) out.notes.push_back(fmt::format("{} needs {}", n.id, needs));
    if (const auto note = licence_note(n, variant); !note.empty()) out.notes.push_back(note);
  }

  // The newest version of a block in the place of the one that is there, as long as nobody has changed its code.
  Result<void> renew(const Node& n, const Block& b) {
    if (std::ranges::contains(out.blocks, b.id)) return {};
    const auto from = *b.from_shop();
    const auto record = read_record(s.root);
    const auto it = record.find(b.id);
    const bool known = it != record.end() && it->second.node == n.id && it->second.version == from.version;
    if (!o.anyway) {
      if (!known && written_code(s, b.id)) {
        return fail("shop", fmt::format("{0}: nothing says how version {1} looked, so nobody can tell whether its code was changed here: karkas shop renew {0} --anyway replaces it all the same", b.id, from.version));
      }
      if (const auto changed = known ? changed_since(s.root, it->second) : ""; !changed.empty()) {
        return fail("shop", fmt::format("{}: {}. Its code belongs to the project now, nothing replaces it", b.id, changed));
      }
    }
    const auto had = known ? it->second : Received{};
    const auto variant = std::ranges::contains(n.variants(), had.variant) ? had.variant : variant_for(s.project, n, from.lang, bases_named(from));
    if (variant.empty()) return fail("shop", fmt::format("{}: version {} has no code in a language of the project", b.id, n.version));
    if (const auto why = in_the_way(s, b.id, n, had.paths(), variant); !why.empty() && !o.anyway) return fail("shop", why);
    auto card = card_of(s, n, b.id, variant);
    say_taken(card, n, [&](const std::string& t) { return id_here(t); });
    out.diff += changed_card(b, had.card, plain_card(card));
    out.blocks.push_back(b.id);
    std::set<std::string> callers;
    for (const auto& l : s.links()) {
      if (l.dst_block == b.id) callers.insert(l.src_block);
    }
    out.notes.push_back(fmt::format("{}: version {} in the place of {}{}", b.id, n.version, from.version,
                                    callers.empty() ? "" : ", run the tests of who calls it: " + base::join(std::vector(callers.begin(), callers.end()), ", ")));
    say_needs(n, variant);
    return {};
  }

  // These blocks, or every one the library has a newer version of.
  Result<TakePlan> newest(const std::vector<std::string>& wanted) {
    std::vector<std::pair<const Node*, const Block*>> older;
    const auto look = [&](const Block& b) {
      const auto from = b.from_shop();
      const auto* n = from ? c.find(from->node) : nullptr;
      if (n != nullptr && n->block && from->version != 0 && from->version < n->version) older.emplace_back(n, &b);
    };
    for (const auto& id : wanted) {
      const auto* b = s.find(id);
      if (b == nullptr || !b->from_shop()) b = taken_already(s, id);
      if (b == nullptr) return fail("shop", fmt::format("the project has no block {} of the library", id));
      look(*b);
    }
    if (wanted.empty()) std::ranges::for_each(s.blocks, look);
    if (older.empty()) {
      const auto who = wanted.empty() ? "every block is" : base::join(wanted, ", ") + (wanted.size() == 1 ? " is" : " are");
      return fail("shop", who + " at the newest version of the library already");
    }
    for (const auto& [n, b] : older) {
      const auto done = renew(*n, *b);
      if (!done && !wanted.empty()) return std::unexpected(done.error());
      if (!done) out.notes.push_back(done.error().message);
    }
    if (out.blocks.empty()) return fail("shop", base::join(out.notes, "; "));
    return std::move(out);
  }

  // Who of these needs a newer version of a node than the project has.
  const Node* too_old_for(const Node& n, int version) const {
    const auto it = std::ranges::find_if(together, [&](const Node* x) {
      const auto need = x->takes_version.find(n.id);
      return need != x->takes_version.end() && version != 0 && version < need->second && taken_already(s, x->id) == nullptr;
    });
    return it == together.end() ? nullptr : *it;
  }

  // Who brings a node nobody named: "login".
  std::string brought_by(const Node& n) const {
    if (std::ranges::contains(asked, &n)) return "";
    std::vector<std::string> out_of;
    for (const auto* a : asked) {
      if (std::ranges::contains(with_taken(c, *a), &n)) out_of.push_back(a->id);
    }
    return base::join(out_of, ", ");
  }

  // A block of the project that guarantees most of this already is worth a word: two that do the same are one too many.
  void look_alike(const Node& n) {
    const auto& gives = n.block->gives;
    for (const auto& b : s.blocks) {
      std::vector<std::string> same;
      for (const auto& g : gives) {
        if (std::ranges::any_of(b.gives, [&](const auto& x) { return x.claim.str() == g.claim.str(); })) same.push_back(g.claim.str());
      }
      if (!same.empty() && same.size() * 2 >= gives.size()) out.notes.push_back(fmt::format("{} guarantees the same as {} already: {}", b.id, n.id, base::join(same, ", ")));
    }
  }

  Result<void> add(const Node& n, bool named) {
    if (const auto* there = taken_already(s, n.id)) {
      if (const auto* who = too_old_for(n, there->from_shop()->version)) {
        auto r = renew(n, *there);
        return r ? std::move(r) : fail("shop", fmt::format("{} needs version {} of {}. {}", who->id, who->takes_version.at(n.id), n.id, r.error().message));
      }
      if (std::ranges::find(out.notes, there->id + " is there already") == out.notes.end()) out.notes.push_back(there->id + " is there already");
      return {};
    }
    if (std::ranges::any_of(cards, [&](const auto& x) { return x.first == &n; })) return {};
    const auto id = o.into.empty() ? n.id : o.into + "." + n.id;
    if (s.find(id) != nullptr) return fail("shop", fmt::format("{} is a block of the project already: take the node into another group", id));
    const auto variant = settled_variant(s, n, language, o.bases);
    if (variant) {
      if (auto r = free_place(s, id, n, *variant); !r) return r;
    } else {
      if (named || !needs_node(n) || !project::is_page_project(s.project)) return std::unexpected(variant.error());
      out.notes.push_back(fmt::format("{} is left out: {}", n.id, variant.error().message));
      return {};
    }
    if (variant->empty()) {
      const auto wanted = language.empty() ? s.project.lang.value : language;
      out.notes.push_back(fmt::format("{} has no code in {}: its card says what it guarantees and by which cases, the agents write it", n.id, wanted));
    }
    stands(n, *variant);
    look_alike(n);
    auto card = card_of(s, n, id, *variant, language);
    if (const auto by = brought_by(n); !by.empty()) card.notes.push_back({.text = std::string(kCameWith) + by});
    cards.emplace_back(&n, std::move(card));
    return {};
  }

  void stands(const Node& n, const std::string& variant) {
    say_needs(n, variant);
    if (const auto on = base_of(variant); !on.empty()) stood_on.insert(on);
    else if (!variant.empty()) own_code.push_back(n.id);
  }

  // Some stand on a wanted base, the others come with their own code: that is said. A base nothing stands on was a mistake.
  Result<void> stand(const std::vector<const Node*>& nodes) {
    std::vector<std::string> idle;
    std::ranges::copy_if(o.bases, std::back_inserter(idle), [&](const auto& b) { return !stood_on.contains(b); });
    if (!idle.empty() && !nodes.empty()) {
      std::vector<std::string> ids;
      std::set<std::string> elsewhere;  // the languages of the project that have it
      for (const auto* n : nodes) {
        ids.push_back(n->id);
        for (const auto* l : project::project_languages(s.project)) {
          if (std::ranges::any_of(idle, [&](const auto& b) { return std::ranges::contains(n->variants(), fmt::format("{}.{}", l->id, b)); })) elsewhere.insert(l->id);
        }
      }
      const auto have = bases_of(s, nodes);
      const auto hint = !elsewhere.empty() ? fmt::format(", but in {}: name the language", base::join(std::vector(elsewhere.begin(), elsewhere.end()), ", "))
                        : have.empty()     ? ""
                                           : ", there is some on " + have;
      return fail("shop", fmt::format("{}: no code that stands on {}{}", base::join(ids, ", "), base::join(idle, ", "), hint));
    }
    if (o.bases.empty() || own_code.empty()) return {};
    const bool one = own_code.size() == 1;
    out.notes.push_back(fmt::format("{} stand{} on no {}: with {} own code", base::join(own_code, ", "), one ? "s" : "", base::join(o.bases, " or "), one ? "its" : "their"));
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

  // The blocks that are to call what was named get the links they have not.
  void callers() {
    for (const auto& user : o.users) {
      std::string fresh;
      for (const auto& [block, n] : targets) {
        if (std::ranges::none_of(s.links(), [&](const auto& l) { return l.src_block == user && l.dst_block == block; })) fresh += "+ call    " + call_line(block, *n) + "\n";
      }
      if (!fresh.empty()) out.diff += "~ @block " + user + "\n" + fresh;
    }
  }

  // Something has to start the program: a project without such a block gets one that calls what was taken.
  void entry() {
    if (targets.empty()) return;
    if (!s.blocks.empty() && std::ranges::any_of(s.blocks, [](const Block& b) { return b.kind == project::BlockKind::Entry; })) return;
    const auto free = [&](const char* id) { return s.find(id) == nullptr && std::ranges::none_of(cards, [&](const auto& x) { return x.second.id == id; }); };
    const std::string id = free("app") ? "app" : "start";
    out.diff += "+ @block " + id + "\n+ purpose starts the program\n+ kind    entry\n+ thread  main\n";
    for (const auto& [block, n] : targets) out.diff += "+ call    " + call_line(block, *n) + "\n";
    out.blocks.push_back(id);
  }

  void aim(const std::vector<std::string>& wanted) {
    for (const auto& id : wanted) {
      for (const auto* n : named_by(c, *c.find(id))) {
        const auto* there = taken_already(s, n->id);
        const auto it = std::ranges::find(cards, n, [](const auto& x) { return x.first; });
        if (there == nullptr && it == cards.end()) continue;  // left out
        const std::pair target(there != nullptr ? there->id : it->second.id, n);
        if (std::ranges::find(targets, target) == targets.end()) targets.push_back(target);
      }
    }
  }

  // All of it is there: the code of another variant comes in the place of the one the project has, as long as that is the library's.
  Result<TakePlan> another(const std::vector<const Node*>& nodes, const std::vector<std::string>& wanted) {
    std::vector<std::string> there;
    for (const auto* n : nodes) {
      const auto& b = *taken_already(s, n->id);
      there.push_back(b.id);
      const auto from = *b.from_shop();
      const auto laid = untouched_variant(s, b.id, *n);
      const auto has = laid.empty() ? variant_for(s.project, *n, from.lang, bases_named(from)) : laid;
      const auto in = !o.language.empty() ? o.language : !has.empty() ? language_of(has) : from.lang;
      auto variant = settled_variant(s, *n, in, o.bases, b.id);
      if (!variant) return std::unexpected(variant.error());
      if (variant->empty()) return fail("shop", fmt::format("{} has no code in {}", n->id, in.empty() ? s.project.lang.value : in));
      if (o.language.empty() && base_of(*variant).empty()) variant = has;  // only a base was named, and this one has no code on it
      stands(*n, *variant);
      if (!o.into.empty() && b.parent != o.into) out.notes.push_back(b.id + " stays where it is");
      if (*variant == has) continue;
      const bool ours = laid.empty() || (from.version != 0 && from.version != n->version);
      if (ours && written_code(s, b.id)) return fail("shop", not_replaced(s, b, *n, has));
      if (const auto why = in_the_way(s, b.id, *n, paths_of(files_in(s, b.id, *n, laid)), *variant); !why.empty()) return fail("shop", why);
      auto will = card_of(s, *n, b.id, *variant);
      say_taken(will, *n, [&](const std::string& t) { return id_here(t); });
      out.diff += changed_card(b, plain_card(card_of(s, *n, b.id, has)), plain_card(will));
      out.blocks.push_back(b.id);
      std::set<std::string> others;  // that call it in the language it had
      for (const auto& l : s.links()) {
        if (l.dst_block == b.id && language_of(*variant) != language_of(has) && !std::ranges::contains(nodes, node_of(l.src_block))) others.insert(l.src_block);
      }
      out.notes.push_back(fmt::format("{}: the code of {}{}{}", b.id, *variant, has.empty() ? ", it had none" : " in the place of " + has,
                                      others.empty() ? "" : ", who calls it has to follow: " + base::join(std::vector(others.begin(), others.end()), ", ")));
    }
    if (auto r = stand(nodes); !r) return std::unexpected(r.error());
    if (out.blocks.empty()) return fail("shop", "the project has it already: " + base::join(there, ", "));
    aim(wanted);
    callers();
    return std::move(out);
  }

  // The block of a node, one that is there or one that comes now; "" = none.
  std::string id_here(const std::string& node) const {
    if (const auto* there = taken_already(s, node)) return there->id;
    const auto it = std::ranges::find_if(cards, [&](const auto& x) { return x.first->id == node; });
    return it == cards.end() ? "" : it->second.id;
  }

  // The node a block of the project came from.
  const Node* node_of(const std::string& block) const {
    const auto* b = s.find(block);
    const auto from = b != nullptr ? b->from_shop() : std::nullopt;
    return from ? c.find(from->node) : nullptr;
  }

  Result<TakePlan> run(const std::vector<std::string>& wanted) {
    if (o.renew) return newest(wanted);
    if (wanted.empty()) return fail("shop", "no node was named");
    if (auto r = check(); !r) return std::unexpected(r.error());
    std::vector<const Node*> nodes, named;
    for (const auto& id : wanted) {
      const auto n = node_named(c, id);
      if (!n) return std::unexpected(n.error());
      named.push_back(*n);
      std::ranges::copy(with_taken(c, **n), std::back_inserter(nodes));
    }
    if ((!o.language.empty() || !o.bases.empty()) && std::ranges::all_of(nodes, [&](const auto* n) { return taken_already(s, n->id) != nullptr; })) return another(nodes, wanted);
    language = o.language.empty() ? common_language(s, nodes, o.bases) : o.language;
    together = nodes;
    for (const auto* n : named) std::ranges::copy(named_by(c, *n), std::back_inserter(asked));
    for (const auto* n : nodes) {
      if (auto r = add(*n, std::ranges::contains(named, n)); !r) return std::unexpected(r.error());
    }
    std::vector<const Node*> new_ones;
    for (const auto& [n, card] : cards) new_ones.push_back(n);
    if (auto r = stand(new_ones); !r) return std::unexpected(r.error());
    if (cards.empty()) {
      std::vector<std::string> there;
      for (const auto& id : wanted) {
        if (const auto* b = taken_already(s, id)) there.push_back(b->id);
      }
      return fail("shop", there.empty() ? base::join(out.notes, "; ") : "the project has it already: " + base::join(there, ", "));
    }
    aim(wanted);
    threads();
    for (auto& [n, card] : cards) {
      say_taken(card, *n, [&](const std::string& t) { return id_here(t); });
      out.diff += as_diff(card);
      out.blocks.push_back(card.id);
    }
    callers();
    entry();
    return std::move(out);
  }
};

// The folders of the nodes of this diff that the approval would not look into by itself.
std::vector<std::string> folders_beside(const fs::path& root, const Catalogue& c, std::string_view diff) {
  std::vector<std::string> out;
  const auto usual = open_shop(root);
  for (const auto& line : base::split(diff, '\n')) {
    const auto words = base::split_ws(line);
    if (words.size() < 3 || words[0] != "+" || words[1] != "origin") continue;
    const auto name = words[2].substr(words[2].find(':') + 1);
    const auto* n = c.find(name.substr(0, name.find('@')));
    if (n == nullptr) continue;
    if (const auto* there = usual.find(n->id); there != nullptr && there->folder == n->folder) continue;
    const auto folder = base::is_within(root, n->folder) ? base::rel_str(root, n->folder) : n->folder;
    if (!std::ranges::contains(out, folder)) out.push_back(folder);
  }
  return out;
}

std::string first_words(std::string_view line) { return std::string(base::trim(line)); }

}  // namespace

Result<TakePlan> plan_take(const Schema& s, const Catalogue& c, const std::vector<std::string>& nodes, const TakeOptions& o) { return Planner{s, c, o, {}, {}, {}, {}, {}, {}, {}, {}}.run(nodes); }

Result<Taken> take(const fs::path& root, const Catalogue& c, const std::vector<std::string>& nodes, const TakeOptions& o, const std::string& from) {
  const auto s = project::load_schema(root);
  if (!s) return std::unexpected(s.error());
  auto plan = plan_take(*s, c, nodes, o);
  if (!plan) return std::unexpected(plan.error());
  auto reason = plan->notes;
  reason.insert(reason.begin(), o.renew ? "brings the newest version of " + base::join(plan->blocks, ", ") : fmt::format("takes {} from the library", base::join(nodes, ", ")));
  auto change = edit::propose_change(root, from, base::join(reason, "; "), plan->diff, {.lang = {}, .folders = folders_beside(root, c, plan->diff)});
  if (!change) return std::unexpected(change.error());
  if (o.renew && o.anyway) {  // the laying believes nobody else that changed code may go
    auto record = read_record(root);
    for (const auto& id : plan->blocks) {
      const auto old = *s->find(id)->from_shop();
      auto& r = record[id];
      if (r.version != old.version) r = {.node = old.node, .variant = "", .version = old.version, .card = "", .files = {}};
      r.forced = c.find(old.node)->version;
    }
    if (auto w = write_record(root, record); !w) return std::unexpected(w.error());
  }
  return Taken{std::move(*change), std::move(plan->blocks), std::move(plan->notes)};
}

std::vector<std::string> idle(const Schema& s, const Catalogue& c) {
  std::vector<std::string> out;
  const auto gone = [&](const std::string& id) { return std::ranges::contains(out, id); };
  const auto needed = [&](const Block& b, const Node* n) {
    if (std::ranges::any_of(s.links(), [&](const auto& l) { return l.dst_block == b.id && !gone(l.src_block); })) return true;
    return n != nullptr && std::ranges::any_of(s.blocks, [&](const Block& x) {
      const auto from = x.from_shop();
      const auto* other = from && x.id != b.id && !gone(x.id) ? c.find(from->node) : nullptr;
      return other != nullptr && std::ranges::contains(with_taken(c, *other), n);
    });
  };
  for (bool more = true; more;) {  // what goes may be the last that needed another one
    more = false;
    for (const auto& b : s.blocks) {
      if (!b.from_shop() || !came_along(b) || gone(b.id) || needed(b, c.find(b.from_shop()->node))) continue;
      out.push_back(b.id);
      more = true;
    }
  }
  return out;
}

Result<Taken> tidy(const fs::path& root, const Catalogue& c, const std::string& from) {
  const auto s = project::load_schema(root);
  if (!s) return std::unexpected(s.error());
  auto blocks = idle(*s, c);
  if (blocks.empty()) return fail("shop", "nothing of the library is there without a use");
  std::string diff;
  for (const auto& id : blocks) diff += "- @block " + id + "\n";
  auto change = edit::propose_change(root, from, fmt::format("came with blocks of the library that are gone, nothing needs it any more: {}", base::join(blocks, ", ")), diff);
  if (!change) return std::unexpected(change.error());
  return Taken{std::move(*change), std::move(blocks), {}};
}

std::vector<const Node*> offers(const Schema& s, const Catalogue& c) {
  std::vector<const Node*> out;
  if (has_imported_code(s)) return out;
  const bool open = project::is_auto_lang(s.project);  // whoever designs it chooses the language too
  for (const auto& n : c.nodes) {
    if (!n.block || taken_already(s, n.id) != nullptr) continue;
    const auto language = open && !n.languages().empty() ? n.languages().front() : std::string();
    const auto settled = settled_variant(s, n, language, {});
    if (settled && !settled->empty() && offered(c, n, language_of(*settled), base_of(*settled))) out.push_back(&n);
  }
  return out;
}

namespace {

Result<Block> filled(const Schema& s, const Catalogue& c, Block card, const Given& named) {
  const auto from = card.from_shop();
  if (!from) return card;
  const auto* now = s.find(card.id);
  if (now != nullptr && (!now->from_shop() || now->from_shop()->node != from->node)) now = nullptr;
  if (now != nullptr && !card.ports.empty()) return card;  // the project's own by now
  const auto found = node_named(c, from->node);
  if (!found) return std::unexpected(found.error());
  const auto& n = **found;
  if (!n.block) return fail("shop", fmt::format("{} is a kit, a card takes one of its nodes: {}", n.id, base::join(n.takes, ", ")));
  if (from->version != 0 && from->version != n.version) return fail("shop", fmt::format("the library has version {} of {}", n.version, n.id));
  if (const auto* there = taken_already(s, n.id, card.id)) return fail("shop", fmt::format("the project has {} already: {}, link to it", n.id, there->id));
  if (now == nullptr && has_imported_code(s)) return fail("shop", fmt::format("the project has code that was imported, a person takes nodes there: karkas shop take {} --anyway", n.id));
  const auto language = from->lang.empty() ? language_beside(s, c, n, named) : from->lang;
  const auto variant = settled_variant(s, n, language, bases_named(*from));
  if (!variant) return std::unexpected(variant.error());
  if (!from->base.empty() && base_of(*variant) != from->base) {
    const auto have = bases_of(s, {&n});
    return fail("shop", fmt::format("{} has no code that stands on {}: {}", n.id, from->base, have.empty() ? "leave base= out" : "there is some on " + have));
  }
  if (now == nullptr || now->ports.empty()) {
    if (auto r = free_place(s, card.id, n, *variant); !r) return std::unexpected(r.error());
  }
  auto full = now != nullptr && !now->ports.empty() ? *now : card_of(s, n, card.id, *variant, language);
  say_taken(full, n, [&](const std::string& t) {
    if (const auto* there = taken_already(s, t, card.id)) return there->id;
    const auto it = named.find(t);
    return it == named.end() ? std::string() : it->second.block;
  });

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
  for (auto& x : card.notes) {
    if (full.notes.size() < project::kMaxNotes && std::ranges::find(full.notes, x.text, &project::TextItem::text) == full.notes.end()) full.notes.push_back(std::move(x));
  }
  full.file = std::move(card.file);
  return full;
}

Given named_in(const std::vector<Block>& cards) {
  Given out;
  for (const auto& b : cards) {
    if (const auto from = b.from_shop()) out.emplace(from->node, Named{*from, b.id});
  }
  return out;
}

}  // namespace

Result<Block> fill_card(const Schema& s, const Catalogue& c, Block card) {
  const auto named = named_in({card});
  return filled(s, c, std::move(card), named);
}

Result<std::vector<std::string>> fill_cards(const fs::path& root, const Catalogue& c) {
  std::vector<std::string> out;
  const auto s = project::load_schema(root);
  if (!s) return std::unexpected(s.error());
  const auto named = named_in(s->blocks);
  for (const auto& b : s->blocks) {
    if (!b.from_shop() || !b.ports.empty()) continue;
    const auto full = filled(*s, c, b, named);
    if (!full) return fail(full.error().code, b.id + ": " + full.error().message);
    if (auto w = base::write_file(root / b.file, project::write_block(*full)); !w) return std::unexpected(w.error());
    out.push_back(b.id);
  }
  return out;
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
    if (const auto words = base::split_ws(text); l.op == '+' && !words.empty() && words.front() == "origin") pieces.back().from_shop = true;
  }
  if (std::ranges::none_of(pieces, &Piece::from_shop)) return std::string(diff);
  std::vector<Block> cards;
  for (const auto& p : pieces) {
    if (!p.from_shop) continue;
    if (!p.fresh) return fail("shop", fmt::format("{}: only a new block comes from the library this way (+ @block, + origin shop:...). Another variant of one that is there: karkas shop take <node> --lang ... --base ...", p.id));
    std::string text;
    for (const auto& l : p.lines) text += l.text + "\n";
    auto card = project::parse_block_text(text, p.id);
    if (!card) return std::unexpected(card.error());
    cards.push_back(std::move(*card));
  }
  const auto named = named_in(cards);
  std::string out;
  auto card = cards.begin();
  for (const auto& p : pieces) {
    if (!p.from_shop) {
      for (const auto& l : p.lines) out += fmt::format("{} {}\n", l.op, l.text);
      continue;
    }
    const auto full = filled(s, c, std::move(*card++), named);
    if (!full) return fail(full.error().code, p.id + ": " + full.error().message);
    out += as_diff(*full);
  }
  return out;
}

namespace {

// The languages somebody names for a project that has none yet; "": it has these already, or none are named.
Result<std::string> new_language(const fs::path& root, std::string_view named) {
  std::vector<std::string> ids;
  for (const auto& w : base::split_ws(named)) {
    const auto small = base::to_lower(w);
    const auto* l = project::language_by_id(small);
    if (l == nullptr && small != "html" && small != "css") return fail("lang", fmt::format("there is no language '{}'", w));
    const auto& id = l != nullptr ? l->id : small;  // of a page: html and css are words of `lang`, no languages with functions
    if (!std::ranges::contains(ids, id)) ids.push_back(id);
  }
  if (ids.empty()) return std::string();
  const auto s = project::load_schema(root);
  if (!s) return std::unexpected(s.error());
  const auto open = project::is_auto_lang(s->project);
  if (open && std::ranges::none_of(analysis::collect_code_files(*s), [](const auto& f) { return !f.skeleton; })) return base::join(ids, " ");
  auto has = base::split_ws(base::to_lower(s->project.lang.value));  // html and css too
  for (const auto* l : project::project_languages(s->project)) {
    if (!std::ranges::contains(has, l->id)) has.push_back(l->id);
  }
  if (!open && std::ranges::all_of(ids, [&](const std::string& id) { return std::ranges::contains(has, id); })) return std::string();
  return fail("lang", open ? "the project has code already: its languages are those of the code" : fmt::format("the project is in {} already", base::join(has, " ")));
}

Result<std::string> filled_in(const fs::path& root, std::string_view diff, const std::string& lang = {}) {
  if (!base::contains(diff, "shop:")) return std::string(diff);
  auto s = project::load_schema(root);
  if (!s) return std::unexpected(s.error());
  if (!lang.empty()) s->project.lang.value = lang;
  return fill_change(*s, open_shop(root), diff);
}

}  // namespace

VoidResult check_proposal(const fs::path& root, std::string_view diff) {
  const auto full = filled_in(root, diff);
  if (!full) return std::unexpected(full.error());
  return edit::check_proposal(root, *full);
}

Result<project::Change> propose_change(const fs::path& root, const std::string& from, const std::string& reason, std::string_view diff, std::string_view lang) {
  const auto gets = new_language(root, lang);
  if (!gets) return std::unexpected(gets.error());
  const auto full = filled_in(root, diff, *gets);
  if (!full) return std::unexpected(full.error());
  return edit::propose_change(root, from, reason, *full, {.lang = *gets, .folders = {}});
}

}  // namespace kk::shop
