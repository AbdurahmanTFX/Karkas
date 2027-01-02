#include "kk/shop/telling.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>

#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::shop {

namespace {

constexpr const char* kKit = "kit";

std::string plural(std::size_t n, const std::string& one) { return fmt::format("{} {}{}", n, one, n == 1 ? "" : "s"); }

const std::string& purpose_of(const Node& n, bool russian) { return russian && !n.ru.empty() ? n.ru : n.purpose; }

std::string language_name(const std::string& id) {
  const auto* l = project::language_by_id(id);
  return l != nullptr ? l->name : id;
}

// "Python, JavaScript; on SQLite too"
std::string languages_of(const Node& n) {
  std::vector<std::string> names, bases;
  for (const auto& id : n.languages()) names.push_back(language_name(id));
  for (const auto& x : n.bases) bases.push_back(x.name);
  return base::join(names, ", ") + (bases.empty() ? "" : "; on " + base::join(bases, ", ") + " too");
}

std::string line_of(const Node& n, std::size_t width, bool russian) {
  const auto end = n.block ? fmt::format("  ({})", n.languages().empty() ? "no code yet" : languages_of(n)) : ": " + base::join(n.takes, ", ");
  return fmt::format("  {:<{}}  {}{}\n", n.id, width, purpose_of(n, russian), end);
}

std::size_t width_of(const std::vector<const Node*>& nodes) {
  std::size_t width = 0;
  for (const auto* n : nodes) width = std::max(width, n->id.size());
  return width;
}

std::string_view how(Fit f) {
  switch (f) {
    case Fit::Exact: return "";
    case Fit::Stronger: return ", more than that";
    case Fit::Kind: return ", one kind of it";
    case Fit::Near: return ", close to it";
  }
  return "";
}

constexpr std::size_t kChoices = 5;   // of nodes that together give what was asked for
constexpr std::size_t kMostHits = 8;  // told of a description line by line: the others have less of it

// "on SQLite: jobs survive a restart, ..." of `n` itself, "job_queue on SQLite: ..." of what comes along with it. "": no code stands on that.
std::string on_base(const Catalogue& c, const Node& n, const std::string& has, const std::string& base, bool russian) {
  const auto* of = c.find(has);
  const auto* on = of == nullptr ? nullptr : of->stands_on(base);
  if (on == nullptr) return {};
  return fmt::format("{}on {}: {}", has == n.id ? "" : has + " ", on->name, russian && !on->ru.empty() ? on->ru : on->text);
}

// "has get(key): get(key) -> value", "near count(): size() -> int", "lacks fly()", of a kit with who of it does so. What only the code on a
// base gives is said with the base: "has survives a restart: on SQLite: ...".
std::string row_text(const Catalogue& c, const Node& n, const Row& r, bool function, bool russian) {
  if (r.match == Match::No) return "lacks " + r.asked;
  const auto& has = *c.find(r.node);
  auto what = on_base(c, n, r.node, r.base, russian);
  if (what.empty()) what = function ? has.block->ports[r.at].signature() + (r.node == n.id ? "" : " of " + r.node) : has.block->gives[r.at].ref();
  return fmt::format("{} {}: {}", r.match == Match::Yes ? "has" : "near", r.asked, what);
}

std::string cover_text(const Cover& c) { return c.give + (c.fit == Fit::Exact ? "" : " " + c.claim.str() + std::string(how(c.fit))); }

}  // namespace

std::string variant_text(const Node& n, std::string_view variant) {
  const auto base = base_of(variant);
  const auto* on = n.stands_on(base);
  return language_name(language_of(variant)) + (base.empty() ? "" : " on " + (on != nullptr ? on->name : base));
}

std::string list_text(const std::vector<const Node*>& nodes, bool russian) {
  std::string out;
  for (const auto* n : nodes) out += line_of(*n, width_of(nodes), russian);
  return out;
}

std::string list_text(const Catalogue& c, bool russian, const Filter& only) {
  std::map<std::string, std::vector<const Node*>> groups;
  std::vector<const Node*> all;
  for (const auto& n : c.nodes) {
    if (!passes(c, n, only)) continue;
    all.push_back(&n);
    groups[n.group].push_back(&n);
  }
  std::string out;
  const auto add = [&](const std::string& group) {
    out += (group.empty() ? "others" : group) + "\n";
    for (const auto* n : groups[group]) out += line_of(*n, width_of(all), russian);
  };
  for (const auto& [group, _] : std::map(groups)) {
    if (group != kKit) add(group);
  }
  if (groups.contains(kKit)) add(kKit);
  return out;
}

std::string to_text(const Catalogue& c, const std::vector<Hit>& hits, bool russian) {
  std::vector<const Node*> nodes;
  for (const auto& h : hits) nodes.push_back(h.node);
  if (!hits.empty() && hits.front().functions.size() + hits.front().gives.size() > 0 && nodes.size() > kMostHits) nodes.resize(kMostHits);
  std::string out;
  const auto width = width_of(nodes);
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    out += line_of(*nodes[i], width, russian);
    for (const auto& r : hits[i].functions) out += std::string(width + 4, ' ') + row_text(c, *nodes[i], r, true, russian) + "\n";
    for (const auto& r : hits[i].gives) out += std::string(width + 4, ' ') + row_text(c, *nodes[i], r, false, russian) + "\n";
    // What the words ask for and only the code on a base has, unless a line has just said so.
    const auto same = [&](const Row& r) { return r.base == hits[i].base && r.node == hits[i].base_node; };
    const auto only = std::ranges::any_of(hits[i].gives, same) ? "" : on_base(c, *nodes[i], hits[i].base_node, hits[i].base, russian);
    if (!only.empty()) out += std::string(width + 4, ' ') + "only " + only + "\n";
  }
  if (hits.size() > nodes.size()) out += fmt::format("  and {} with less of it\n", hits.size() - nodes.size());
  return out;
}

std::string node_text(const Catalogue& c, const Node& n, bool russian) {
  std::vector<std::string> comes;
  for (const auto* x : with_taken(c, n)) {
    if (x != &n) comes.push_back(x->id);
  }
  if (!n.block) {
    const auto shown = n.examples().empty() ? "" : fmt::format("its blocks at work together: karkas shop about {} --lang {}\n", n.id, base::join(n.examples(), " | "));
    return fmt::format("{}, a kit: {}\nbrings: {}\n{}take it: karkas shop take {}\n", n.id, purpose_of(n, russian), base::join(comes, ", "), shown, n.id);
  }
  auto out = fmt::format("{}, version {}{}: {}\n", n.id, n.version, n.author.empty() ? "" : ", by " + n.author, purpose_of(n, russian));
  std::vector<std::string> functions;
  for (const auto& p : n.block->ports) functions.push_back(p.signature());
  out += "functions: " + base::join(functions, "; ") + "\n";
  if (!n.modes.empty()) {
    const auto width = std::ranges::max(n.modes, {}, [](const Mode& m) { return m.id.size(); }).id.size();
    out += "modes:\n";
    for (const auto& m : n.modes) out += fmt::format("  {:<{}}  {}\n", m.id, width, russian && !m.ru.empty() ? m.ru : m.text);
  }
  out += "guarantees:\n";
  for (std::size_t i = 0; i < n.block->gives.size(); ++i) {
    const auto& g = n.block->gives[i];
    const auto ru = n.gives_ru.find(g.id);
    const auto cases = std::ranges::count_if(n.block->proofs, [&](const project::Proof& p) { return p.ref() == g.ref(); });
    const auto text = russian && ru != n.gives_ru.end() ? ru->second : i < n.block->invs.size() ? n.block->invs[i].text : "";
    out += fmt::format("  G{}  {}\n      {}, {}\n", g.id, text, g.claim.str(), plural(static_cast<std::size_t>(cases), "case"));
  }
  const auto in = [&](const std::string& text, const std::string& ru) { return russian && !ru.empty() ? ru : text; };
  std::vector<std::string> limits, rights;
  for (const auto& l : n.limits) limits.push_back(in(l.text, l.ru));
  if (!limits.empty()) out += "limits: " + base::join(limits, "; ") + "\n";
  for (const auto& r : n.rights) rights.push_back(r.kind + ", " + in(r.why, r.ru));
  if (!rights.empty()) out += "beside computing: " + base::join(rights, "; ") + "\n";
  std::vector<std::string> spoken;
  for (const auto& s : n.speaks) spoken.push_back(fmt::format("{}{} {} {}", s.function, s.parameter.empty() ? "" : "." + s.parameter, s.parameter.empty() ? "gives" : "is", s.type));
  for (const auto& t : n.turns) spoken.push_back(fmt::format("{} turns {} into {}{}", t.function, t.from, t.to, t.loses.empty() ? "" : " and loses " + t.loses));
  if (!spoken.empty()) out += "common types: " + base::join(spoken, "; ") + "\n";
  std::vector<std::string> code;
  for (const auto& v : n.variants()) {
    const double noticed = n.noticed(v);
    const auto needs = needs_of(n, v);
    const auto by = n.writers.find(v);
    code.push_back(fmt::format("{} ({}{}{})", variant_text(n, v), by == n.writers.end() ? "" : fmt::format("by {}, ", by->second), noticed < 0 ? "not measured" : fmt::format("its tests notice {:.0f}% of small wrong changes", 100 * noticed),
                               needs.empty() ? "" : ", needs " + needs));
  }
  out += "code: " + (code.empty() ? "none yet, the card says what it guarantees" : base::join(code, ", ")) + "\n";
  for (const auto& v : n.variants()) {
    if (const auto note = licence_note(n, v); !note.empty()) out += (base_of(v).empty() ? "" : variant_text(n, v) + ", ") + note + "\n";
  }
  for (const auto& x : n.bases) out += fmt::format("on {}: {} (base={})\n", x.name, russian && !x.ru.empty() ? x.ru : x.text, x.id);
  if (!comes.empty()) out += fmt::format("works with: {} (come{} too)\n", base::join(comes, ", "), comes.size() == 1 ? "s" : "");
  if (!n.about(russian).empty()) out += fmt::format("how to use it: karkas shop about {}\n", n.id);
  out += fmt::format("take it: karkas shop take {0}, or a new card with the line `origin shop:{0}`\n", n.id);
  return out;
}

namespace {

Result<std::string> about_text(const Node& n, const std::string& language, bool russian) {
  auto text = n.about(russian);
  if (text.empty()) text = n.about(!russian);
  if (text.empty()) return fmt::format("{0} has no description yet: karkas shop show {0}\n", n.id);
  const auto have = n.examples();
  text = std::string(base::trim(text)) + "\n";
  if (language.empty()) return have.empty() ? text : text + fmt::format("\nan example: karkas shop about {} --lang {}\n", n.id, base::join(have, " | "));
  const auto files = n.example(language);
  if (files.empty()) return fail("shop", fmt::format("{} has no example in {}{}", n.id, language, have.empty() ? "" : ", but in " + base::join(have, ", ")));
  for (const auto& [name, code] : files) text += fmt::format("\n{}, {}:\n\n```{}\n{}\n```\n", name, language_name(language), language, base::trim(code));
  return text;
}

}  // namespace

std::string to_text(const Choice& c) {
  std::string out;
  for (const auto& o : c.options) {
    out += fmt::format("{}: {}{}\n", base::join(o.nodes, " + "), plural(o.blocks.size(), "block"), o.blocks.size() > o.nodes.size() ? " (" + base::join(o.blocks, ", ") + ")" : "");
    for (const auto& x : o.covers) out += fmt::format("  {}: {}\n", x.need.str(), cover_text(x));
    if (!o.also.empty()) out += "  also: " + base::join(o.also, ", ") + "\n";
  }
  if (c.cut) out += "there are more choices: ask for more, or for less at a time\n";
  for (const auto& need : c.open) {
    out += "no node gives " + need.str() + "\n";
    for (const auto& x : c.closest) {
      if (x.need == need) out += fmt::format("  closest: {} {}\n", x.give, x.claim.str());
    }
  }
  return out.empty() ? "nothing was asked for\n" : out;
}

std::string to_text(const Family& f) {
  auto out = base::join(f.nodes, ", ");
  if (f.shares.empty()) return out + ": nothing in common\n";
  out += "\n";
  for (const auto& s : f.shares) out += fmt::format("  {}: {}\n", s.claim.str(), base::join(s.gives, ", "));
  return out;
}

std::string types_text(const Catalogue& c, bool russian) {
  std::string out;
  for (const auto& t : c.types) {
    out += fmt::format("{}: {}\n", t.id, russian && !t.ru.empty() ? t.ru : t.means);
    std::vector<std::string> gives, takes, turns;
    for (const auto& n : c.nodes) {
      for (const auto& s : n.speaks) {
        if (s.type == t.id) (s.parameter.empty() ? gives : takes).push_back(n.id + "." + s.function + (s.parameter.empty() ? "" : "." + s.parameter));
      }
      for (const auto& x : n.turns) {
        if (x.from == t.id) turns.push_back(fmt::format("{} ({}.{})", x.to, n.id, x.function));
      }
    }
    if (!gives.empty()) out += "  given by " + base::join(gives, ", ") + "\n";
    if (!takes.empty()) out += "  taken by " + base::join(takes, ", ") + "\n";
    if (!turns.empty()) out += "  becomes " + base::join(turns, ", ") + "\n";
  }
  return out;
}

std::string to_text(const Catalogue& c, const Way& w, bool russian) {
  const auto means = [&](const std::string& id) {
    const auto* t = c.type(id);
    return fmt::format("{}: {}\n", id, t == nullptr ? "" : russian && !t->ru.empty() ? t->ru : t->means);
  };
  if (w.steps.empty()) return means(w.from) + "both speak it: hand it on as it is, only its form may need another name\n";
  auto out = means(w.from) + means(w.to);
  std::vector<std::string> nodes;
  for (const auto& s : w.steps) {
    const auto port = std::ranges::find(s.node->block->ports, s.turn->function, &project::Port::name);
    out += fmt::format("{} -> {}: {}.{}{}\n", s.turn->from, s.turn->to, s.node->id, port == s.node->block->ports.end() ? s.turn->function : port->signature(),
                       s.turn->loses.empty() ? "" : ", LOSES " + s.turn->loses + ": ask the human first");
    if (std::ranges::find(nodes, s.node->id) == nodes.end()) nodes.push_back(s.node->id);
  }
  return out + fmt::format("take it: karkas shop take {}\n", base::join(nodes, " "));
}

std::string offer_text(const std::vector<const Node*>& nodes, bool open) {
  if (nodes.empty()) return {};
  std::string out =
      "Ready blocks with tested code (the library). Where the idea needs what one of them does, take it instead of designing your own: its card has `@block <id>`, "
      "`purpose` (what it is for here), `kind leaf` and `origin shop:<node>`" +
      std::string(open ? " with the language you chose, `origin shop:<node> lang=python` (cpp, javascript)" : "") +
      ", nothing else; the program fills in the functions and guarantees, and its code when the human has approved. Others link to it with `call <id>:<fn>`; it "
      "calls nobody. Never take one the idea does not need.\n";
  if (std::ranges::any_of(nodes, [](const Node* n) { return !n->bases.empty(); })) {
    out += "Some have other code beside their own: `base=<name>` at the end of the line origin takes it, where the idea needs what it says there.\n";
  }
  for (const auto* n : nodes) {
    std::vector<std::string> functions;
    for (const auto& p : n->block->ports) functions.push_back(p.name);
    out += fmt::format("- {}: {}. {}{}", n->id, n->purpose, base::join(functions, ", "), n->takes.empty() ? "" : ". Works with: " + base::join(n->takes, ", "));
    for (const auto& x : n->bases) out += fmt::format(". `base={}`: {}", x.id, x.text);
    out += "\n";
  }
  return out;
}

std::string to_text(const Taken& t) {
  auto out = fmt::format("proposed {}: {}\n", t.change.id, base::join(t.blocks, ", "));
  for (const auto& n : t.notes) out += "note: " + n + "\n";
  return out + fmt::format("the cards and the code come with its approval: karkas approve {}\n", t.change.id);
}

Result<std::string> answer(const std::filesystem::path& root, const Catalogue& c, const Ask& ask, const std::string& from) {
  if (ask.join == std::vector<std::string>{"types"}) return types_text(c, ask.russian);
  if (c.nodes.empty()) return fail("shop", "no ready blocks lie on this computer yet: karkas shop update brings the library");
  if (!ask.join.empty()) {
    if (ask.join.size() != 2) return fail("shop", "join takes two: what gives and what takes, `camera_2d.update` `other.show.place`, or two common types");
    const auto w = way(c, ask.join[0], ask.join[1], ask.how.language);
    if (!w) return std::unexpected(w.error());
    return to_text(c, *w, ask.russian);
  }
  if (!ask.take.empty() || ask.how.renew) {
    const auto taken = take(root, c, ask.take, ask.how, from);
    if (!taken) return std::unexpected(taken.error());
    return to_text(*taken);
  }
  if (!ask.needs.empty()) {
    std::vector<project::Claim> needs;
    for (const auto& text : ask.needs) {
      auto need = need_of(c, text);
      if (!need) return std::unexpected(need.error());
      needs.push_back(std::move(*need));
    }
    return to_text(pick(c, needs, kChoices, [&](const Node& n) { return offered(c, n); }));
  }
  if (!ask.about.empty()) {
    const auto n = node_named(c, ask.about);
    if (!n) return std::unexpected(n.error());
    return about_text(**n, ask.how.language, ask.russian);
  }
  if (!ask.node.empty()) {
    const auto n = node_named(c, ask.node);
    if (!n) return std::unexpected(n.error());
    return node_text(c, **n, ask.russian);
  }
  const auto& w = ask.wanted;
  const auto said = base::join(base::split(base::trim(to_text(w)), '\n'), "; ");
  if (!w.described()) {
    const auto list = list_text(c, ask.russian, w.filter);
    return list.empty() ? fmt::format("nothing in the library is of that kind ({}): karkas shop list\n", said) : list;
  }
  const auto found = match(c, w);
  auto out = to_text(c, found, ask.russian);
  // No single one gives all of it: the smallest choices that do.
  const auto lacks = [](const Hit& h) { return std::ranges::any_of(h.gives, [](const Row& r) { return r.match == Match::No; }); };
  if (w.gives.size() > 1 && (found.empty() || lacks(found.front()))) {
    for (const auto& o : together(c, w).options) out += fmt::format("together: {} ({}: {})\n", base::join(o.nodes, " + "), plural(o.blocks.size(), "block"), base::join(o.blocks, ", "));
  }
  return out.empty() ? fmt::format("nothing in the library is about '{}': karkas shop list\n", said) : out;
}

}  // namespace kk::shop
