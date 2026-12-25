// The formulas of the parts written into the cards: a changed copy of the cards is put together, checked, then taken.
#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/model.hpp"
#include "kk/project/rely.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/words.hpp"

namespace kk::edit {

using guarantees::Assembly;
using project::Block;
using project::Claim;
using project::ClaimRef;
using project::Dictionary;
using project::Give;
using project::Need;
using project::PartDecl;
using project::Word;

namespace {

bool has(const std::vector<std::string>& list, std::string_view x) { return std::ranges::find(list, x) != list.end(); }

// Fields the loader of the schema fills, not the card.
void keep_place(Block& now, const Block& was) {
  now.dir = was.dir;
  now.parent = was.parent;
  now.children = was.children;
  now.depth = was.depth;
  now.note_txt = was.note_txt;
}

// The lines of a card in the order of its parts, each part by identifier.
void in_order(Block& b) {
  std::map<std::string, std::size_t> place;
  for (std::size_t i = 0; i < b.parts.size(); ++i) place.emplace(b.parts[i].name, i);
  auto key = [&](const auto& x) { return std::pair(place.contains(x.part) ? place.at(x.part) : b.parts.size(), x.id); };
  std::ranges::stable_sort(b.gives, {}, key);
  std::ranges::stable_sort(b.needs, {}, key);
  std::ranges::stable_sort(b.proofs, {}, key);
}

// What holds for the code as it is now. A guarantee whose evidence changed is only as sure as whoever says that it holds.
void hold(const Assembly& a, std::size_t part, Give& g, Says says) {
  const auto now = guarantees::evidence_hash(a, part, g);
  const bool moved = g.at != now;
  g.at = now;
  if (moved) g.kill = -1;
  if (says == Says::Human) g.trust = "human";
  else if (says == Says::Test) g.trust = "test";
  else if (moved && (g.trust == "human" || g.trust == "test")) g.trust = "code";
}

std::string line_of(const Give& g) {
  return fmt::format("{}|{}|{}|{}|{}|{}|{}|{:.2f}", g.claim.str(), g.inner, g.trust, base::join(g.evidence, ","), g.at, g.rely, g.doubt, g.kill);
}

// The part of an assembly that says what another one's part says: the same name in the same block.
std::size_t same_part(const Assembly& a, const guarantees::PartNode& p) { return *a.find(p.block, p.name); }

// One formula on its way to the card.
struct Writer {
  Writer(const Assembly& a, std::size_t index, const FormulaDraft& draft)
      : before(a), was(a.parts[index]), d(draft), next(std::make_unique<project::Schema>(*a.schema)), card(next->find_mut(was.block)) {}

  const Assembly& before;
  const guarantees::PartNode& was;
  const FormulaDraft& d;
  std::unique_ptr<project::Schema> next;
  Block* card;
  MarkResult out;
  bool new_words = false;
  std::set<int> restated;  // the guarantees of the card the draft writes again

  // Whether the draft says how a guarantee of the card stands to the code of today.
  [[nodiscard]] bool speaks_of(int id) const { return d.whole || restated.contains(id) || has(d.holds, fmt::format("G{}", id)); }

  void problem(std::string text) {
    if (!has(out.problems, text)) out.problems.push_back(std::move(text));
  }

  std::optional<Claim> claim(const std::string& text) {
    auto c = project::parse_claim(text);
    if (c) return std::move(*c);
    problem(fmt::format("'{}' is no claim: {}", text, c.error().message));
    return std::nullopt;
  }

  // The words of the draft that the claims use, with what they are kinds and parts of.
  void words(const std::vector<Claim>& claims) {
    std::vector<std::string> open;
    for (const auto& c : claims) {
      open.insert(open.end(), c.args.begin(), c.args.end());
      open.insert(open.end(), c.when.begin(), c.when.end());
    }
    std::set<std::string> seen;
    std::vector<Word> fresh;
    while (!open.empty()) {
      const auto name = std::move(open.back());
      open.pop_back();
      if (!seen.insert(name).second) continue;
      const auto it = std::ranges::find(d.words, name, &Word::name);
      if (it == d.words.end()) continue;
      fresh.push_back(*it);
      for (const auto* list : {&it->is, &it->of, &it->excludes}) open.insert(open.end(), list->begin(), list->end());
    }
    std::ranges::sort(fresh, {}, &Word::name);
    auto dict = next->words.own();
    if (dict.project.empty()) dict.project = next->project.name;
    for (const auto& c : project::merge_words(dict, fresh)) {
      problem(fmt::format("the dictionary has '{}' with another meaning ({}, not {}): use it as it is there or take another name", c.name, c.have, c.got));
    }
    for (const auto& w : fresh) {
      if (before.schema->words.find(w.name) != nullptr) continue;
      out.words.push_back(w.name);
      if (const auto near = before.schema->words.nearest(w.name); !near.empty()) out.notes.push_back(fmt::format("the new word {} looks like {}, which the dictionary has", w.name, near));
    }
    std::vector<std::string> areas = d.defines;
    areas.insert(areas.end(), d.implements.begin(), d.implements.end());
    for (const auto& a : d.areas) {
      if (!has(areas, a.name) || next->words.has_area(a.name) || std::ranges::find(dict.areas, a.name, &project::Area::name) != dict.areas.end()) continue;
      dict.areas.push_back(a);
      out.words.push_back(a.name);
    }
    new_words = !out.words.empty();
    if (new_words) next->words = project::Words(std::move(dict));
  }

  // The highest number the part's own lines or anybody's references use.
  [[nodiscard]] int last_number(char letter) const {
    int last = 0;
    auto see = [&](const ClaimRef& r, const std::string& at_block) {
      if (r.letter == letter && r.part == was.name && (r.block.empty() ? at_block : r.block) == was.block) last = std::max(last, r.id);
    };
    for (const auto& b : before.schema->blocks) {
      for (const auto& n : b.needs) {
        see({"", n.part, 'A', n.id}, b.id);
        if (const auto r = project::parse_claim_ref(n.by)) see(*r, b.id);
      }
      for (const auto& g : b.gives) {
        see({"", g.part, 'G', g.id}, b.id);
        if (const auto r = g.rely.empty() ? Result<project::Rely>(project::Rely{}) : project::parse_rely(g.rely, g.part); r && !g.rely.empty()) {
          for (const auto& x : r->refs()) see(x, b.id);
        }
      }
    }
    return last;
  }

  // Which line on the card a drafted one is: by its identifier, else by its claim.
  template <class T>
  const T* match(const std::vector<const T*>& mine, std::set<int>& taken, char letter, const std::string& id, const Claim& c) {
    for (const auto* x : mine) {
      const bool it = id.empty() ? x->claim == c : fmt::format("{}{}", letter, x->id) == id;
      if (!it) continue;
      if (!taken.insert(x->id).second) {
        if (!id.empty()) problem(fmt::format("{} is written twice", id));
        continue;
      }
      return x;
    }
    if (!id.empty() && !mine.empty() && std::ranges::none_of(mine, [&](const T* x) { return fmt::format("{}{}", letter, x->id) == id; })) {
      problem(fmt::format("{} is not on the card of {}: leave the identifier out for a new line", id, was.id()));
    }
    return nullptr;
  }

  // "builds(table) & G2" → "A1 & G2": what is said by its claim gets its identifier.
  static std::string by_name(std::string rely, const std::vector<std::pair<std::string, std::string>>& names) {
    for (const auto& [text, ref] : names) rely = base::replace_all(rely, text, ref);
    return std::string(base::trim(rely));
  }

  void lines() {
    std::vector<std::pair<const GiveDraft*, Claim>> gives;
    std::vector<std::pair<const NeedDraft*, Claim>> needs;
    std::vector<Claim> all;
    for (const auto& x : d.gives) {
      if (auto c = claim(x.claim)) all.push_back(gives.emplace_back(&x, std::move(*c)).second);
    }
    for (const auto& x : d.needs) {
      if (auto c = claim(x.claim)) all.push_back(needs.emplace_back(&x, std::move(*c)).second);
    }
    words(all);
    areas();
    for (const auto& id : d.holds) known(id, "holds");
    for (const auto& id : d.gone) known(id, "gone");

    std::vector<std::pair<std::string, std::string>> names;  // a claim as it was written → its identifier
    std::set<int> taken;
    int number = last_number('A');
    std::vector<Need> new_needs;
    for (const auto& [x, c] : needs) {
      const auto* old = match(was.needs, taken, 'A', x->id, c);
      if (const auto twin = std::ranges::find(new_needs, c, &Need::claim); twin != new_needs.end()) continue;
      Need n;
      if (old != nullptr) n = *old;
      n.part = was.name;
      n.id = old != nullptr ? old->id : ++number;
      n.claim = c;
      if (!x->by.empty() || old == nullptr || old->claim != c) n.by = x->by;
      const auto id = fmt::format("A{}", n.id);
      names.emplace_back(x->claim, id);
      names.emplace_back(c.str(), id);
      if (old == nullptr) out.added.push_back(id);
      else if (old->claim != n.claim || old->by != n.by) out.changed.push_back(id);
      new_needs.push_back(std::move(n));
    }
    rest(was.needs, taken, 'A', new_needs);

    taken.clear();
    number = last_number('G');
    std::vector<Give> new_gives;
    for (const auto& [x, c] : gives) {
      const auto* old = match(was.gives, taken, 'G', x->id, c);
      if (const auto twin = std::ranges::find(new_gives, c, &Give::claim); twin != new_gives.end()) {
        for (const auto& e : x->evidence) {
          if (!has(twin->evidence, e)) twin->evidence.push_back(e);
        }
        continue;
      }
      Give g;
      if (old != nullptr) g = *old;
      g.part = was.name;
      g.id = old != nullptr ? old->id : ++number;
      g.claim = c;
      g.inner = x->inner;
      if (!x->evidence.empty() && !std::ranges::is_permutation(x->evidence, g.evidence)) g.evidence = x->evidence;
      g.rely = x->rely;
      g.doubt = x->doubt;
      const bool same = old != nullptr && old->claim == g.claim && old->inner == g.inner && old->evidence == g.evidence;
      if (!same) {
        g.trust = x->source.empty() ? "code" : x->source;
        g.kill = -1;
      } else if (g.trust == "code" && !x->source.empty()) {
        g.trust = x->source;
      }
      const auto id = fmt::format("G{}", g.id);
      names.emplace_back(x->claim, id);
      names.emplace_back(c.str(), id);
      if (old != nullptr && old->claim != g.claim && drop_proofs(g.id)) out.notes.push_back(fmt::format("{} says something else now: its tests have to be linked again", id));
      new_gives.push_back(std::move(g));
    }
    restated = taken;
    rest(was.gives, taken, 'G', new_gives);
    // Longer claims first: "keeps(order) @x" before "keeps(order)".
    std::ranges::stable_sort(names, std::greater{}, [](const auto& p) { return p.first.size(); });
    for (auto& g : new_gives) g.rely = by_name(std::move(g.rely), names);

    if (card->part(was.name) == nullptr) {
      PartDecl p;
      p.name = was.name;
      card->parts.push_back(std::move(p));
    }
    std::erase_if(card->needs, [&](const Need& n) { return n.part == was.name; });
    std::erase_if(card->gives, [&](const Give& g) { return g.part == was.name; });
    std::ranges::move(new_needs, std::back_inserter(card->needs));
    std::ranges::move(new_gives, std::back_inserter(card->gives));
    in_order(*card);
  }

  // Every identifier under holds and gone has to be there.
  void known(const std::string& id, const char* where) {
    const auto it = [&](const auto* x) { return x->ref() == was.name + "." + id; };
    if (std::ranges::none_of(was.gives, it) && std::ranges::none_of(was.needs, it)) problem(fmt::format("{} under '{}' is not on the card of {}", id, where, was.id()));
  }

  // The lines of the card the draft did not speak of: they stay when it says so or when it speaks only of a change.
  template <class T>
  void rest(const std::vector<const T*>& mine, const std::set<int>& taken, char letter, std::vector<T>& into) {
    for (const auto* x : mine) {
      if (taken.contains(x->id)) continue;
      const auto id = fmt::format("{}{}", letter, x->id);
      if (!has(d.gone, id) && (!d.whole || has(d.holds, id))) {
        into.push_back(*x);
        continue;
      }
      out.gone.push_back(id);
      if (letter == 'G') drop_proofs(x->id);
    }
  }
  bool drop_proofs(int id) {
    return std::erase_if(card->proofs, [&](const project::Proof& p) { return p.part == was.name && p.id == id; }) > 0;
  }

  void areas() {
    if (d.defines.empty() && d.implements.empty()) return;
    if (card->areas.empty()) card->areas.emplace_back();
    auto& a = card->areas.front();
    auto add = [](std::vector<std::string>& into, const std::vector<std::string>& more) {
      for (const auto& x : more) {
        if (!has(into, x)) into.push_back(x);
      }
    };
    add(a.defines, d.defines);
    add(a.implements, d.implements);
  }

  // What the checks of the cards say now and did not say before.
  void check() {
    std::set<std::string> known;
    for (const auto& i : project::check_words(before.schema->words)) known.insert(i.message);
    for (const auto& i : project::check_formula(before.schema->words, *was.card)) known.insert(i.message);
    auto say = [&](const std::vector<project::FormulaIssue>& issues) {
      for (const auto& i : issues) {
        if (known.contains(i.message)) continue;
        if (i.severity == 'E') problem(i.message);
        else if (i.code == "G22" || i.code == "G23") out.notes.push_back(i.message);
      }
    };
    if (new_words) say(project::check_words(next->words));
    say(project::check_formula(next->words, *card));
    for (const auto& n : card->needs) {
      if (n.part != was.name || n.by.empty() || n.by == "outside") continue;
      const auto ref = project::parse_claim_ref(n.by);
      const auto& block = ref ? ref->block : n.by;
      if (const auto* b = block.empty() ? card : next->find(block); b == nullptr || !b->has_code()) {
        problem(fmt::format("{} {} names {}, and there is no such block with code: name <block>:<part>.G<n>, <part>.G<n>, a block, outside or nobody", n.ref(), n.claim.str(), n.by));
      }
    }
    // The card has to be readable the way it is written.
    if (const auto again = project::parse_block_text(project::write_block(*card), card->file); !again) problem(again.error().message);
  }

  void check_code(const Assembly& after, std::size_t part) {
    const auto& p = after.parts[part];
    for (const auto* g : p.gives) {
      const auto e = guarantees::evidence_of(after, part, *g);
      const auto id = fmt::format("G{}", g->id);
      if (g->evidence.empty() && g->trust == "code") problem(fmt::format("{} {} has no evidence: name the functions of {} that show it", id, g->claim.str(), p.id()));
      for (const auto& name : e.missing) problem(fmt::format("{} {}: its evidence '{}' is no function of {}", id, g->claim.str(), name, p.id()));
      for (const auto& name : e.outside) problem(fmt::format("{} {}: its evidence '{}' belongs to another part of the block", id, g->claim.str(), name));
      const bool on_card = std::ranges::contains(was.gives, g->id, &Give::id);
      if (on_card && !speaks_of(g->id) && g->at != guarantees::evidence_hash(after, part, *g)) {
        problem(fmt::format("the code under {} {} changed, and nothing is said of it: name it under 'holds' or 'gone', or say what it guarantees now", id, g->claim.str()));
      }
    }
    if (!p.used_by.empty() && std::ranges::all_of(p.gives, [](const Give* g) { return g->inner; })) {
      std::vector<std::string> users;
      for (const auto u : p.used_by) users.push_back(after.parts[u].id());
      problem(fmt::format("{} is used by {}, and the formula guarantees nothing to them: say what a caller relies on", p.id(), base::join(users, ", ")));
    }
    for (const auto& s : after.support) {
      if (s.part != part || (s.met != guarantees::Met::Nobody && s.met != guarantees::Met::Broken)) continue;
      out.notes.push_back(fmt::format("nobody meets A{} {}", s.need->id, s.need->claim.str()));
    }
  }

  // The hashes of the code the formula was written for.
  void sign(const Assembly& after, std::size_t part) {
    for (auto& g : card->gives) {
      if (g.part != was.name) continue;
      const auto old = std::ranges::find_if(was.gives, [&](const Give* x) { return x->id == g.id; });
      const auto id = fmt::format("G{}", g.id);
      if (speaks_of(g.id) || old == was.gives.end() || line_of(**old) != line_of(g)) hold(after, part, g, Says::Code);
      if (old == was.gives.end()) out.added.push_back(id);
      else if (line_of(**old) != line_of(g)) out.changed.push_back(id);
    }
    const auto it = std::ranges::find(card->parts, was.name, &PartDecl::name);
    it->code = guarantees::rest_hash(after, part);
  }
};

}  // namespace

Marks::Marks(project::Schema schema, analysis::UnitGraph graph, Disk disk)
    : disk_(disk), schema_(std::make_unique<project::Schema>(std::move(schema))), graph_(std::make_unique<analysis::UnitGraph>(std::move(graph))), assembly_(guarantees::assemble(*schema_, *graph_)) {}

Result<Block*> Marks::card(std::string_view id) {
  auto* b = schema_->find_mut(id);
  if (b == nullptr || !b->has_code()) return fail("not_found", fmt::format("there is no block '{}' with code", id));
  if (disk_ == Disk::Hold) return b;
  bool other = false;
  auto now = project::load_block_file(schema_->root / b->file, b->file);
  if (!now) return std::unexpected(now.error());
  if (project::write_block(*now) != project::write_block(*b)) {
    keep_place(*now, *b);
    *b = std::move(*now);
    other = true;
  }
  if (const auto text = base::read_file(schema_->root / project::kWordsFile)) {
    auto d = project::parse_words(*text, project::kWordsFile);
    if (!d) return std::unexpected(d.error());
    if (project::write_words(*d) != project::write_words(schema_->words.own())) {
      schema_->words = project::Words(std::move(*d));
      other = true;
    }
  }
  if (other) assembly_ = guarantees::assemble(*schema_, *graph_);
  return b;
}

Result<std::size_t> Marks::part_at(std::string_view id) {
  const auto colon = id.rfind(':');
  const auto block = id.substr(0, colon);
  if (auto b = card(block); !b) return std::unexpected(b.error());
  const auto [first, last] = assembly_.of(block);
  if (colon == std::string_view::npos && last - first == 1) return first;  // a block of one part
  if (const auto at = colon == std::string_view::npos ? std::nullopt : assembly_.find(id)) return *at;
  std::vector<std::string> names;
  for (auto i = first; i < last; ++i) names.push_back(assembly_.parts[i].id());
  return fail("not_found", fmt::format("there is no part '{}': {} has {}", id, block, base::join(names, ", ")));
}

VoidResult Marks::take(std::unique_ptr<project::Schema> next, std::string_view block) {
  auto write = [&](const std::string& path, const std::string& text) { return disk_ == Disk::Hold ? VoidResult{} : base::write_file(next->root / path, text); };
  if (const auto words = project::write_words(next->words.own()); words != project::write_words(schema_->words.own())) {
    if (auto r = write(std::string(project::kWordsFile), words); !r) return r;
  }
  const auto& now = *next->find(block);
  if (const auto text = project::write_block(now); text != project::write_block(*schema_->find(block))) {
    if (auto r = write(now.file, text); !r) return r;
  }
  schema_ = std::move(next);
  assembly_ = guarantees::assemble(*schema_, *graph_);
  return {};
}

Result<MarkResult> Marks::write_formula(std::string_view id, const FormulaDraft& d) {
  const auto at = part_at(id);
  if (!at) return std::unexpected(at.error());
  Writer w(assembly_, *at, d);
  const std::string block = w.was.block;
  w.lines();
  w.check();
  const auto after = guarantees::assemble(*w.next, *graph_);
  const auto part = same_part(after, w.was);
  w.check_code(after, part);
  if (!w.out.problems.empty()) {
    w.out.added.clear();
    w.out.changed.clear();
    w.out.gone.clear();
    w.out.words.clear();
    return std::move(w.out);
  }
  w.sign(after, part);
  auto by_number = [](const std::string& a, const std::string& b) { return std::pair(a[0] != 'G', std::stoi(a.substr(1))) < std::pair(b[0] != 'G', std::stoi(b.substr(1))); };
  for (auto* list : {&w.out.added, &w.out.changed, &w.out.gone}) std::ranges::sort(*list, by_number);
  w.out.delta = guarantees::delta_of(assembly_, after);
  if (auto r = take(std::move(w.next), block); !r) return std::unexpected(r.error());
  return std::move(w.out);
}

Result<MarkResult> Marks::still_holds(std::string_view id, const std::vector<std::string>& ids, Says says) {
  const auto at = part_at(id);
  if (!at) return std::unexpected(at.error());
  const auto& p = assembly_.parts[*at];
  MarkResult out;
  for (const auto& x : ids) {
    if (std::ranges::none_of(p.gives, [&](const Give* g) { return fmt::format("G{}", g->id) == x; })) out.problems.push_back(fmt::format("{} is not on the card of {}", x, p.id()));
  }
  auto next = std::make_unique<project::Schema>(*schema_);
  auto* b = next->find_mut(p.block);
  for (auto& g : b->gives) {
    const auto name = fmt::format("G{}", g.id);
    if (g.part != p.name || (!ids.empty() && !has(ids, name))) continue;
    for (const auto& gone : guarantees::evidence_of(assembly_, *at, g).missing) {
      out.problems.push_back(fmt::format("{} {}: its evidence '{}' is not in the code any more, the formula has to be written again", name, g.claim.str(), gone));
    }
    const auto was = line_of(g);
    hold(assembly_, *at, g, says);
    if (line_of(g) != was) out.changed.push_back(name);
  }
  if (!out.problems.empty()) {
    out.changed.clear();
    return out;
  }
  const auto decl = std::ranges::find(b->parts, p.name, &PartDecl::name);
  if (ids.empty() && decl != b->parts.end()) decl->code = guarantees::rest_hash(assembly_, *at);
  const std::string block = p.block;
  if (auto r = take(std::move(next), block); !r) return std::unexpected(r.error());
  return out;
}

Result<guarantees::Division> Marks::divide(std::string_view block, bool split) {
  const auto b = card(block);
  if (!b) return std::unexpected(b.error());
  auto d = guarantees::keep(*graph_, **b, split);
  std::set<std::string> behind;  // parts whose formula was not up to date before
  for (const auto& x : guarantees::behind(assembly_)) {
    if (assembly_.parts[x.part].block == block) behind.insert(assembly_.parts[x.part].name);
  }
  auto next = std::make_unique<project::Schema>(*schema_);
  auto* now = next->find_mut(block);
  now->parts = d.parts;
  auto lost = [&](const auto& x) { return now->part(x.part) == nullptr; };
  std::erase_if(now->gives, lost);
  std::erase_if(now->needs, lost);
  std::erase_if(now->proofs, lost);
  in_order(*now);
  const auto after = guarantees::assemble(*next, *graph_);
  for (auto& p : now->parts) {
    // Functions that left the part did not change it.
    if (!p.code.empty() && !behind.contains(p.name)) p.code = guarantees::rest_hash(after, *after.find(block, p.name));
  }
  if (auto r = take(std::move(next), block); !r) return std::unexpected(r.error());
  return d;
}

VoidResult Marks::forget(std::string_view id) {
  const auto at = part_at(id);
  if (!at) return std::unexpected(at.error());
  const auto& p = assembly_.parts[*at];
  const std::string block = p.block;
  auto next = std::make_unique<project::Schema>(*schema_);
  auto* b = next->find_mut(block);
  auto mine = [&](const auto& x) { return x.part == p.name; };
  std::erase_if(b->gives, mine);
  std::erase_if(b->needs, mine);
  std::erase_if(b->proofs, mine);
  if (b->parts.size() == 1) b->areas.clear();  // of several parts nobody knows whose they are
  if (const auto it = std::ranges::find(b->parts, p.name, &PartDecl::name); it != b->parts.end()) it->code.clear();
  return take(std::move(next), block);
}

Result<std::vector<guarantees::Rename>> Marks::carry_renames() {
  const auto found = guarantees::renames(assembly_);
  std::set<std::string> blocks;
  for (const auto& r : found) blocks.insert(r.block);
  for (const auto& id : blocks) {
    if (auto b = card(id); !b) return std::unexpected(b.error());
    auto next = std::make_unique<project::Schema>(*schema_);
    auto* b = next->find_mut(id);
    std::vector<Give*> touched;
    for (const auto& r : found) {
      if (r.block != id) continue;
      for (auto& p : b->parts) std::ranges::replace(p.units, r.from, r.to);
      for (auto& g : b->gives) {
        if (!has(g.evidence, r.from)) continue;
        std::ranges::replace(g.evidence, r.from, r.to);
        touched.push_back(&g);
      }
    }
    const auto after = guarantees::assemble(*next, *graph_);
    for (auto* g : touched) {  // its part may be gone from the card
      if (const auto part = after.find(id, g->part)) g->at = guarantees::evidence_hash(after, *part, *g);
    }
    if (auto r = take(std::move(next), id); !r) return std::unexpected(r.error());
  }
  return found;
}

Result<Give*> Marks::give_at(std::string_view ref) {
  const auto r = project::parse_claim_ref(ref);
  if (!r || r->block.empty() || r->letter != 'G') return fail("args", fmt::format("'{}' is no guarantee: <block>:<part>.G<n>", ref));
  if (auto b = card(r->block); !b) return std::unexpected(b.error());
  auto* b = schema_->find_mut(r->block);
  const auto it = std::ranges::find_if(b->gives, [&](const Give& g) { return g.part == r->part && g.id == r->id; });
  if (it == b->gives.end()) return fail("not_found", fmt::format("there is no guarantee {}", ref));
  return &*it;
}

VoidResult Marks::add_proof(std::string_view ref, const std::string& test) {
  const auto g = give_at(ref);
  if (!g) return std::unexpected(g.error());
  const auto r = *project::parse_claim_ref(ref);
  auto next = std::make_unique<project::Schema>(*schema_);
  auto* b = next->find_mut(r.block);
  if (std::ranges::any_of(b->proofs, [&](const project::Proof& p) { return p.part == r.part && p.id == r.id && p.test == test; })) return {};
  project::Proof p;
  p.part = r.part;
  p.id = r.id;
  p.test = test;
  b->proofs.push_back(std::move(p));
  in_order(*b);
  return take(std::move(next), r.block);
}

VoidResult Marks::set_kill(std::string_view ref, double kill, double all) {
  const auto g = give_at(ref);
  if (!g) return std::unexpected(g.error());
  const auto r = *project::parse_claim_ref(ref);
  auto next = std::make_unique<project::Schema>(*schema_);
  auto* b = next->find_mut(r.block);
  auto& x = b->gives[static_cast<std::size_t>(*g - schema_->find(r.block)->gives.data())];
  x.kill = std::clamp(kill, 0.0, 1.0);
  if (x.trust != "human" && project::tests_vouch(kill, all)) x.trust = "test";
  else if (x.trust == "test") x.trust = "code";
  return take(std::move(next), r.block);
}

std::string to_text(const MarkResult& r) {
  std::string out;
  if (!r.problems.empty()) {
    out = "nothing was written:\n";
    for (const auto& p : r.problems) out += "- " + p + "\n";
    return out;
  }
  std::vector<std::string> what;
  for (const auto& [sign, list] : {std::pair('+', &r.added), std::pair('~', &r.changed), std::pair('-', &r.gone)}) {
    for (const auto& id : *list) what.push_back(sign + id);
  }
  out = "written: " + (what.empty() ? std::string("nothing changed") : base::join(what, " ")) + "\n";
  if (!r.words.empty()) out += "new words: " + base::join(r.words, ", ") + "\n";
  for (const auto& n : r.notes) out += "note: " + n + "\n";
  if (!r.delta.empty()) out += guarantees::to_text(r.delta);
  return out;
}

}  // namespace kk::edit
