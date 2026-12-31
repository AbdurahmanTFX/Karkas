#include "kk/shop/packing.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <regex>
#include <set>
#include <system_error>
#include <utility>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/words.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

using project::Block;

namespace {

// "Counter.add", "Ring::push" as the card names the function.
std::string on_card(const std::string& function) {
  const auto last = function.find_last_of(":.");
  return base::to_ident(last == std::string::npos ? function : function.substr(last + 1));
}

// What a test is called after its guarantee: "the number grows by one" of "...::test_counter_G1_the_number_grows_by_one" and of
// "data.counter/contract: counter.G1 the number grows by one". A test with another kind of name keeps it.
std::string case_of(const project::Proof& p) {
  if (const auto plain = p.ref() + " "; p.test.contains(plain)) return p.test.substr(p.test.find(plain) + plain.size());
  const auto python = fmt::format("test_{}_G{}_", p.part, p.id);
  if (const auto at = p.test.find(python); at != std::string::npos) return base::replace_all(p.test.substr(at + python.size()), "_", " ");
  auto name = p.test;
  for (const char* before : {"::", " > ", ": "}) {
    if (const auto at = name.rfind(before); at != std::string::npos) name = name.substr(at + std::string_view(before).size());
  }
  return name;
}

// "include/counter.hpp" as every node has it: "api/counter.hpp".
std::string usual_place(const project::Dirs& dirs, const std::string& path) {
  for (const auto& [own, usual] : {std::pair(&dirs.api, "api/"), std::pair(&dirs.impl, "impl/"), std::pair(&dirs.tests, "tests/")}) {
    if (path.starts_with(*own + "/")) return usual + path.substr(own->size() + 1);
  }
  return path;
}

// What the code of the block stands on (docs/adr/0103), as the node it came from tells it. No base: its own code.
struct StandsOn {
  const Base* base = nullptr;
  std::map<std::string, std::vector<Link>> links;
  std::map<std::string, std::vector<std::string>> install;  // "python" -> "argon2-cffi 25.1.0 MIT"
};
StandsOn stands_on(const Catalogue& c, const Block& b) {
  const auto from = b.from_shop();
  const auto* n = from ? c.find(from->node) : nullptr;
  StandsOn on;
  if (n == nullptr) return on;
  on.base = n->stands_on(from->base);
  const std::string base = on.base == nullptr ? "" : on.base->id;
  for (const auto& [variant, what] : n->install) {
    if (base_of(variant) == base) on.install[language_of(variant)] = what;
  }
  for (const auto& [variant, links] : n->links) {
    if (base_of(variant) == base) on.links[language_of(variant)] = links;
  }
  return on;
}

// The lines of the node that tell it.
std::string lines_of(const StandsOn& on, const std::set<std::string>& languages) {
  const auto line = [&](const char* directive, const std::string& text) {
    return text.empty() ? std::string() : project::format_line(directive, fmt::format("{} {}: {}", on.base->id, on.base->name, text)) + "\n";
  };
  std::string out;
  if (on.base != nullptr) out = line("base", on.base->text) + line("base_ru", on.base->ru);
  const std::string base = on.base == nullptr ? "" : "." + on.base->id;
  for (const auto& [language, all] : on.install) {
    if (!languages.contains(language)) continue;
    for (const auto& what : all) out += project::format_line("install", language + base + " " + what) + "\n";
  }
  for (const auto& [language, links] : on.links) {
    if (!languages.contains(language)) continue;
    for (const auto& l : links) out += project::format_line("link", fmt::format("{}{} {} {}", language, base, l.package, base::join(l.targets, " "))) + "\n";
  }
  return out;
}

// The files of the block by the folder of the node they go to, "python" + `suffix`.
std::map<std::string, std::string> files_of(const project::Schema& s, const Block& b, const fs::path& root, const std::string& suffix) {
  std::map<std::string, std::string> out;
  for (const auto& f : analysis::collect_code_files(s)) {
    const auto* lang = project::language_of(f.path);
    if (f.block != b.id || f.skeleton || f.role == "mock" || lang == nullptr || !f.path.starts_with(b.dir + "/")) continue;
    if (auto text = base::read_file(root / f.path)) out[fmt::format("{}{}/{}", lang->id, suffix, usual_place(s.project.dirs, f.path.substr(b.dir.size() + 1)))] = std::move(*text);
  }
  return out;
}

Result<void> can_be_packed(const project::Schema& s, const Block* b, std::string_view id) {
  if (b == nullptr) {
    const auto file = "/" + base::replace_all(std::string(id), ".", "/") + "/";
    const auto broken = std::ranges::find_if(s.issues, [&](const project::Issue& i) { return base::contains(i.loc.file, file); });
    return fail("shop", fmt::format("there is no block '{}'{}", id, broken == s.issues.end() ? "" : ": " + broken->str()));
  }
  if (const auto why = refusal(s, id); !why.empty()) return fail("shop", fmt::format("{}: {}", id, why));
  return {};
}

// "answer: { token, wait }" is about a function, one of its parameters or what it gives back; any other note is the project's own.
bool of_function(const Block& b, const project::TextItem& note) {
  const auto end = note.text.find(':');
  const auto word = base::to_lower(note.text.substr(0, end));
  if (end == std::string::npos || !base::is_ident(word)) return false;
  return std::ranges::any_of(b.ports, [&](const project::Port& p) {
    const auto names = [&](const std::string& text) {  // as a word of its own
      const auto all = base::split_ws(base::to_lower(std::regex_replace(text, std::regex("[^A-Za-z0-9_]+"), " ")));
      return std::ranges::contains(all, word);
    };
    return names(p.name) || names(p.ret) || std::ranges::any_of(p.params, names);
  });
}

// The card as a node has it, without what is true of one project only.
Block card_of(const Block& from, const std::string& name, std::vector<std::string>& missing) {
  Block b = from;
  b.id = name;
  b.origin = {};
  std::erase_if(b.notes, [&](const project::TextItem& n) { return !of_function(from, n); });
  b.areas.clear();
  for (auto& p : b.parts) {
    p.code.clear();
    p.units.clear();
  }
  if (b.parts.size() == 1 && b.parts.front().name == name) b.parts.clear();
  for (auto& g : b.gives) {
    g.trust = "code";
    g.at.clear();
    g.rely.clear();
    g.doubt.clear();
    g.kill = -1;
    std::vector<std::string> functions;
    for (const auto& e : g.evidence) {
      if (auto f = on_card(e); std::ranges::find(functions, f) == functions.end() && b.port(f) != nullptr) functions.push_back(std::move(f));
    }
    g.evidence = std::move(functions);
  }
  for (const auto& n : b.needs) missing.push_back(fmt::format("{} {}: a node has no needs, an inv line says what it is handed", n.ref(), n.claim.str()));
  b.needs.clear();
  for (auto& p : b.proofs) p.test = case_of(p);
  return b;
}

bool in_russian(std::string_view text) {
  return std::ranges::any_of(text, [](char c) { return static_cast<unsigned char>(c) == 0xD0 || static_cast<unsigned char>(c) == 0xD1; });
}

// The words of these claims the shop does not know, with what they are kinds and parts of.
std::vector<project::Word> new_words(const project::Words& words, const Catalogue& c, const Block& card, std::vector<std::string>& missing) {
  std::vector<std::string> open;
  for (const auto& g : card.gives) {
    open.insert(open.end(), g.claim.args.begin(), g.claim.args.end());
    open.insert(open.end(), g.claim.when.begin(), g.claim.when.end());
  }
  std::set<std::string> seen;
  std::set<std::string> wanted;
  auto shop = c.words.own();
  while (!open.empty()) {
    const auto name = std::move(open.back());
    open.pop_back();
    const auto* w = words.find(name);
    if (w == nullptr || !seen.insert(name).second) continue;
    if (c.words.find(name) != nullptr) {
      for (const auto& x : project::merge_words(shop, {*w})) missing.push_back(fmt::format("the library knows the word {} as \"{}\", the project as \"{}\"", x.name, x.have, x.got));
      continue;
    }
    wanted.insert(name);
    for (const auto* list : {&w->is, &w->of, &w->excludes}) open.insert(open.end(), list->begin(), list->end());
  }
  std::vector<project::Word> out;
  for (const auto& w : words.own().words) {
    if (!wanted.contains(w.name)) continue;
    out.push_back(w);
    out.back().trivia = {};
  }
  return out;
}

// The predicates of these claims only the project has.
std::vector<project::Predicate> new_predicates(const project::Words& words, const Catalogue& c, const Block& card) {
  std::vector<project::Predicate> out;
  for (const auto& p : words.own().predicates) {
    if (c.words.predicate(p.name) != nullptr || std::ranges::none_of(card.gives, [&](const project::Give& g) { return g.claim.pred == p.name; })) continue;
    out.push_back(p);
    out.back().trivia = {};
  }
  return out;
}

Result<void> add_words(const fs::path& file, std::vector<project::Word> words, std::vector<project::Predicate> predicates) {
  project::Dictionary d;
  if (const auto text = base::read_file(file)) {
    auto there = project::parse_words(*text, file.generic_string());
    if (!there) return std::unexpected(there.error());
    d = std::move(*there);
  }
  if (d.project.empty()) d.project = "shop";
  (void)project::merge_words(d, words);
  std::ranges::move(predicates, std::back_inserter(d.predicates));
  return base::write_file(file, project::write_words(d));
}

}  // namespace

std::string refusal(const project::Schema& s, std::string_view block) {
  const auto* b = s.find(block);
  if (b == nullptr) return "there is no such block";
  if (b->kind == project::BlockKind::Group) return "a group has no code, a node is one block";
  if (b->kind == project::BlockKind::Entry) return "the entry block belongs to its program";
  if (project::is_page_project(s.project) && (b->language.empty() || b->language == "javascript")) return "the code of a page is a classic script, a node keeps modules";
  if (b->external()) return "its code was imported and lies outside of its folder";
  if (!b->uses.empty() || !b->calls.empty() || !b->states.empty()) return "it has links. A node is handed what it needs by whoever uses it: give the block a parameter for it first";
  if (std::ranges::any_of(b->ports, [](const project::Port& p) { return p.dir != project::PortDir::Fn; })) return "it has ports, a node has functions only";
  if (b->parts.size() > 1) return "it has several parts, a node is one: make blocks of them first";
  return {};
}

Result<Packed> pack(const fs::path& root, std::string_view block, const fs::path& folder, const Catalogue& c, std::string_view as) {
  const auto s = project::load_schema(root);
  if (!s) return std::unexpected(s.error());
  const auto* b = s->find(block);
  if (auto r = can_be_packed(*s, b, block); !r) return std::unexpected(r.error());
  const auto on = stands_on(c, *b);
  const auto files = files_of(*s, *b, root, on.base == nullptr ? "" : "." + on.base->id);
  if (std::ranges::all_of(files, [](const auto& f) { return base::contains(f.first, "/tests/"); })) return fail("shop", fmt::format("{} has no code yet", block));
  const auto name = as.empty() ? b->id.substr(b->id.rfind('.') + 1) : std::string(as);
  if (!base::is_ident(name)) return fail("shop", fmt::format("'{}' is no name of a node: small letters, digits and _, a letter first", name));
  std::error_code ec;
  if (fs::exists(folder / name, ec)) return fail("shop", fmt::format("{} has a node {} already: another name (--as), or remove it first", folder.generic_string(), name));

  Packed out;
  out.node = name;
  const auto card = card_of(*b, name, out.missing);
  std::string text = "@node " + name + "\n";
  if (in_russian(card.purpose.value)) text += project::format_line("ru", project::format_free_text(card.purpose.value)) + "\n";
  std::set<std::string> languages;
  for (const auto& [path, _] : files) languages.insert(language_of(path.substr(0, path.find('/'))));
  text += project::format_line("group", "own") + "\n" + project::format_line("version", "1") + "\n" + lines_of(on, languages) + "\n" + project::write_block(card);
  const auto put = [&](const std::string& path, const std::string& what) -> VoidResult {
    out.files.push_back(path);
    return base::write_file(folder / path, what);
  };
  if (auto w = put(name + "/node.ksl", text); !w) return std::unexpected(w.error());
  for (const auto& [path, code] : files) {
    if (auto w = put(name + "/" + path, code); !w) return std::unexpected(w.error());
  }
  auto words = new_words(s->words, c, card, out.missing);
  auto predicates = new_predicates(s->words, c, card);
  if (!words.empty() || !predicates.empty()) {
    if (auto w = add_words(folder / project::kWordsFile, std::move(words), std::move(predicates)); !w) return std::unexpected(w.error());
    out.files.emplace_back(project::kWordsFile);
  }

  auto now = c;
  now.problems.clear();
  add_folder(now, folder);
  std::ranges::copy(now.problems, std::back_inserter(out.missing));
  if (const auto* n = now.find(name)) std::ranges::move(check_node(now, *n), std::back_inserter(out.missing));
  return out;
}

std::string to_text(const Packed& p) {
  auto out = fmt::format("node {}\n  {}\n", p.node, base::join(p.files, "\n  "));
  for (const auto& m : p.missing) out += "missing: " + m + "\n";
  return out;
}

}  // namespace kk::shop
