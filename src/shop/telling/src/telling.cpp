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

std::string list_text(const Catalogue& c, bool russian) {
  std::map<std::string, std::vector<const Node*>> groups;
  std::vector<const Node*> all;
  for (const auto& n : c.nodes) {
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

std::string node_text(const Catalogue& c, const Node& n, bool russian) {
  std::vector<std::string> comes;
  for (const auto* x : with_taken(c, n)) {
    if (x != &n) comes.push_back(x->id);
  }
  if (!n.block) return fmt::format("{}, a kit: {}\nbrings: {}\ntake it: karkas shop take {}\n", n.id, purpose_of(n, russian), base::join(comes, ", "), n.id);
  auto out = fmt::format("{}, version {}: {}\n", n.id, n.version, purpose_of(n, russian));
  std::vector<std::string> functions;
  for (const auto& p : n.block->ports) functions.push_back(p.signature());
  out += "functions: " + base::join(functions, "; ") + "\nguarantees:\n";
  for (std::size_t i = 0; i < n.block->gives.size(); ++i) {
    const auto& g = n.block->gives[i];
    const auto ru = n.gives_ru.find(g.id);
    const auto cases = std::ranges::count_if(n.block->proofs, [&](const project::Proof& p) { return p.ref() == g.ref(); });
    const auto text = russian && ru != n.gives_ru.end() ? ru->second : i < n.block->invs.size() ? n.block->invs[i].text : "";
    out += fmt::format("  G{}  {}\n      {}, {}\n", g.id, text, g.claim.str(), plural(static_cast<std::size_t>(cases), "case"));
  }
  std::vector<std::string> code;
  for (const auto& v : n.variants()) {
    const double noticed = n.noticed(v);
    const auto needs = n.install.find(v);
    code.push_back(fmt::format("{} ({}{})", variant_text(n, v), noticed < 0 ? "not measured" : fmt::format("its tests notice {:.0f}% of small wrong changes", 100 * noticed),
                               needs == n.install.end() ? "" : ", needs " + needs->second));
  }
  out += "code: " + (code.empty() ? "none yet, the card says what it guarantees" : base::join(code, ", ")) + "\n";
  for (const auto& x : n.bases) out += fmt::format("on {}: {} (base={})\n", x.name, russian && !x.ru.empty() ? x.ru : x.text, x.id);
  if (!comes.empty()) out += fmt::format("works with: {} (come{} too)\n", base::join(comes, ", "), comes.size() == 1 ? "s" : "");
  out += fmt::format("take it: karkas shop take {0}, or a new card with the line `origin shop:{0}`\n", n.id);
  return out;
}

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

std::string offer_text(const std::vector<const Node*>& nodes, bool open) {
  if (nodes.empty()) return {};
  std::string out =
      "Ready blocks with tested code (the shop). Where the idea needs what one of them does, take it instead of designing your own: its card has `@block <id>`, "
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

Result<std::string> answer(const std::filesystem::path& root, const Catalogue& c, const Ask& ask, const std::string& from) {
  if (!ask.take.empty()) {
    const auto taken = take(root, c, ask.take, ask.how, from);
    if (!taken) return std::unexpected(taken.error());
    auto out = fmt::format("proposed {}: {}\n", taken->change.id, base::join(taken->blocks, ", "));
    for (const auto& n : taken->notes) out += "note: " + n + "\n";
    return out + fmt::format("the cards and the code come with its approval: karkas approve {}\n", taken->change.id);
  }
  if (!ask.needs.empty()) {
    std::vector<project::Claim> needs;
    for (const auto& text : ask.needs) {
      auto need = need_of(c, text);
      if (!need) return std::unexpected(need.error());
      needs.push_back(std::move(*need));
    }
    return to_text(pick(c, needs));
  }
  if (!ask.node.empty()) {
    const auto n = node_named(c, ask.node);
    if (!n) return std::unexpected(n.error());
    return node_text(c, **n, ask.russian);
  }
  if (ask.words.empty()) return list_text(c, ask.russian);
  const auto found = find_words(c, ask.words);
  return found.empty() ? fmt::format("nothing in the shop is about '{}': karkas shop list\n", ask.words) : list_text(found, ask.russian);
}

}  // namespace kk::shop
