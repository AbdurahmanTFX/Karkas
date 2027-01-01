#include "kk/guarantees/book.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/guarantees/subjects.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

namespace {

constexpr std::size_t kNames = 12;  // names of a list in an answer

std::string some(const std::vector<std::string>& names, std::size_t most = kNames) {
  if (names.size() <= most) return base::join(names, ", ");
  return base::join(std::vector<std::string>(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(most)), ", ") + fmt::format(" and {} more", names.size() - most);
}

std::string id_of(const Assembly& a, std::size_t part, const project::Give& g) { return fmt::format("{}.G{}", a.parts[part].id(), g.id); }

// "<- io.fse:table.G1", "<- nobody"
std::string met_by(const Assembly& a, const Support& s) {
  if (s.met != Met::Given && s.met != Met::Named) return std::string(to_string(s.met)) + (s.met == Met::Trusted ? " " + s.need->by : "");
  std::vector<std::string> by;
  for (const auto& [part, g] : s.by) by.push_back(id_of(a, part, *g));
  return base::join(by, ", ");
}

// "table carded": a part and what its formula is worth, for the line of a block.
std::string part_state(const Book& b, std::size_t i) {
  const auto& p = b.assembly().parts[i];
  return p.name + " " + state_of(p);
}

// The claim with what it stands on, as on the card.
std::string give_text(const Book& b, std::size_t part, const project::Give& g) {
  auto out = g.claim.str();
  if (g.inner) out += " kind=impl";
  if (g.trust != "code") out += " src=" + g.trust;
  if (!g.evidence.empty()) out += " ev=" + base::join(g.evidence, ",");
  if (!g.rely.empty()) out += " rely=" + g.rely;
  if (g.kill >= 0) out += fmt::format(" kill={:.2f}", g.kill);
  if (!g.doubt.empty()) out += "  DOUBT: " + g.doubt;
  const auto* old = b.behind(part);
  if (old != nullptr && std::ranges::find(old->claims, &g) != old->claims.end()) out += "  (its code changed)";
  return out;
}

std::string part_text(const Book& b, std::size_t i) {
  const auto& a = b.assembly();
  const auto& p = a.parts[i];
  std::string out = fmt::format("{} {}, {} lines", p.id(), state_of(p), p.lines);
  auto names = [&](const std::vector<std::size_t>& parts) {
    std::vector<std::string> ids;
    for (const auto k : parts) ids.push_back(a.parts[k].id());
    return some(ids);
  };
  if (!p.used_by.empty()) out += ", used by " + names(p.used_by);
  if (!p.uses.empty()) out += ", uses " + names(p.uses);
  out += "\n";
  const auto* old = b.behind(i);
  if (!p.gives.empty()) out += "guarantees\n";
  for (const auto* g : p.gives) out += fmt::format("  G{} {}\n", g->id, give_text(b, i, *g));
  if (old != nullptr && old->rest) out += "  (code outside this evidence changed too)\n";
  if (!p.needs.empty()) out += "needs\n";
  for (const auto& s : a.support) {
    if (s.part == i) out += fmt::format("  A{} {} <- {}\n", s.need->id, s.need->claim.str(), met_by(a, s));
  }
  std::vector<std::string> units;
  for (const auto u : p.units) units.push_back(b.graph().units[u].name);
  if (!units.empty()) out += "functions: " + some(units, 40) + "\n";
  return out;
}

// "lib.fse:table.G1, lib.read:frame.G2": the guarantees that are named; none when it names something else.
std::vector<project::ClaimRef> guarantees_in(std::string_view what) {
  std::vector<project::ClaimRef> out;
  for (const auto& word : base::split_ws(base::replace_all(std::string(what), ",", " "))) {
    auto ref = project::parse_claim_ref(word);
    if (!ref || ref->letter != 'G' || ref->block.empty()) return {};
    out.push_back(std::move(*ref));
  }
  return out;
}

// Who relies on these guarantees: asked before they are changed, all of them together.
Result<std::string> relied_text(const Book& b, const std::vector<project::ClaimRef>& refs) {
  const auto& a = b.assembly();
  std::string out;
  std::set<std::string> changed;
  std::vector<std::string> tests;
  for (const auto& r : refs) {
    const auto at = part_named(a, r.block + ":" + r.part);
    if (!at) return std::unexpected(at.error());
    const auto& p = a.parts[*at];
    const auto g = std::ranges::find(p.gives, r.id, &project::Give::id);
    if (g == p.gives.end()) {
      std::vector<std::string> ids;
      for (const auto* x : p.gives) ids.push_back(fmt::format("G{}", x->id));
      return fail("not_found", fmt::format("{} has {}", p.id(), ids.empty() ? "no guarantee" : base::join(ids, ", ")));
    }
    if (!changed.insert(r.str()).second) continue;
    out += fmt::format("{} {}\n", r.str(), give_text(b, *at, **g));
    for (const auto& x : p.card->proofs) {
      if (x.part == p.name && x.id == r.id) tests.push_back(x.test);
    }
  }
  if (!tests.empty()) out += "tests: " + base::join(tests, ", ") + "\n";

  std::string met, shaken;
  for (const auto& s : a.support) {
    if (s.met != Met::Given && s.met != Met::Named) continue;
    std::vector<std::string> others;
    for (const auto& [part, g] : s.by) {
      if (auto id = id_of(a, part, *g); !changed.contains(id)) others.push_back(std::move(id));
    }
    if (others.size() == s.by.size()) continue;
    met += fmt::format("  {}.A{} {}{}\n", a.parts[s.part].id(), s.need->id, s.need->claim.str(), others.empty() ? "" : ", " + base::join(others, " ") + " gives it too");
  }
  for (const auto& id : a.lost([&](const std::string& ref) { return changed.contains(ref); })) {
    if (changed.contains(id)) continue;
    const auto ref = project::parse_claim_ref(id);
    const auto at = a.find(ref->block, ref->part);
    shaken += fmt::format("  {} {}\n", id, (*std::ranges::find(a.parts[*at].gives, ref->id, &project::Give::id))->claim.str());
  }
  if (!met.empty()) out += "needs met by " + std::string(changed.size() == 1 ? "it" : "them") + "\n" + met;
  if (!shaken.empty()) out += "to look at again when " + std::string(changed.size() == 1 ? "it changes" : "they change") + "\n" + shaken;
  if (met.empty() && shaken.empty()) out += "no need is met by it, nothing rests on it\n";
  return out;
}

}  // namespace

Book::Book(project::Schema schema, analysis::UnitGraph graph)
    : schema_(std::move(schema)), graph_(std::move(graph)), assembly_(assemble(schema_, graph_)), behind_(guarantees::behind(assembly_)), subjects_(subjects_of(assembly_)) {
  for (const auto& x : behind_) subjects_[x.part].state = "stale";
}

Result<std::unique_ptr<Book>> Book::open(analysis::Index& idx, analysis::ICodeAnalyzer* analyzer) {
  if (idx.schema() == nullptr) return fail("index", "the index was not brought up to date yet");
  auto schema = *idx.schema();
  auto graph = analysis::build_units(schema, idx.cached_facts(analysis::collect_code_files(schema), analyzer));
  return std::make_unique<Book>(std::move(schema), std::move(graph));
}

const Behind* Book::behind(std::size_t part) const {
  const auto it = std::ranges::find(behind_, part, &Behind::part);
  return it == behind_.end() ? nullptr : &*it;
}

int Book::marked() const {
  return static_cast<int>(std::ranges::count_if(assembly_.parts, [](const PartNode& p) { return !p.gives.empty(); }));
}

Result<std::size_t> part_named(const Assembly& a, std::string_view id) {
  const auto colon = id.rfind(':');
  const auto block = id.substr(0, colon);
  const auto [first, last] = a.of(block);
  if (first == last) return fail("not_found", fmt::format("there is no block '{}' with code", block));
  if (colon == std::string_view::npos && last - first == 1) return first;
  if (colon != std::string_view::npos) {
    if (const auto at = a.find(id)) return *at;
  }
  std::vector<std::string> names;
  for (auto i = first; i < last; ++i) names.push_back(a.parts[i].id());
  return fail("not_found", fmt::format("'{}' is not one part: {} has {}", id, block, base::join(names, ", ")));
}

std::string overview_text(const Book& b) {
  const auto& a = b.assembly();
  const int all = static_cast<int>(a.parts.size()), with = b.marked();
  const auto& words = b.schema().words.own();
  std::string out = with == 0 ? fmt::format("no part has a formula yet ({} parts)\n", all) : fmt::format("{} of {} parts have a formula\n", with, all);
  const auto conditions = std::ranges::count_if(words.words, &project::Word::condition);
  if (!words.empty()) {
    out += fmt::format("dictionary: {} types, {} conditions, {} areas, {} rules\n", static_cast<std::ptrdiff_t>(words.words.size()) - conditions, conditions, words.areas.size(), words.rules.size());
  }
  std::vector<std::string> fog;
  for (std::size_t i = 0; i < a.parts.size();) {
    const auto [first, last] = a.of(a.parts[i].block);
    i = last;
    if (!a.parts[first].declared) {
      fog.push_back(a.parts[first].block);
      continue;
    }
    std::vector<std::string> states;
    for (auto k = first; k < last; ++k) states.push_back(part_state(b, k));
    out += fmt::format("{}: {}\n", a.parts[first].block, base::join(states, ", "));
  }
  if (!fog.empty()) out += "not divided yet: " + some(fog) + "\n";
  std::vector<std::string> old, open;
  for (const auto& x : b.behind()) old.push_back(a.parts[x.part].id());
  if (!old.empty()) out += "behind their code: " + some(old, 40) + "\n";
  for (const auto& s : a.support) {
    if (s.met == Met::Nobody || s.met == Met::Broken) open.push_back(fmt::format("{}.A{} {}", a.parts[s.part].id(), s.need->id, s.need->claim.str()));
  }
  if (!open.empty()) out += "nobody meets: " + some(open, 20) + "\n";
  for (const auto& c : a.circles) out += "rest on each other: " + base::join(c, ", ") + "\n";
  return out;
}

Result<std::string> card_text(const Book& b, std::string_view what) {
  const auto& a = b.assembly();
  if (const auto refs = guarantees_in(what); !refs.empty()) return relied_text(b, refs);
  if (what.find(':') != std::string_view::npos) {
    const auto at = part_named(a, what);
    if (!at) return std::unexpected(at.error());
    return part_text(b, *at);
  }
  if (!what.empty() && b.schema().find(what) == nullptr) return fail("not_found", fmt::format("there is no block '{}'", what));
  auto out = to_text(a, formula_of(a, what));
  const auto [first, last] = a.of(what);
  if (first == last) return out;
  out += "parts\n";
  for (auto i = first; i < last; ++i) {
    std::vector<std::string> ids;
    for (const auto* g : a.parts[i].gives) ids.push_back(fmt::format("G{}", g->id));
    out += fmt::format("  {}, {} lines{}{}\n", part_state(b, i), a.parts[i].lines, ids.empty() ? "" : ", " + base::join(ids, " "), b.behind(i) != nullptr ? " (behind its code)" : "");
  }
  return out;
}

Result<std::string> find_text(const Book& b, std::string_view task, const FindOptions& o) {
  const auto profile = Profile::named(o.profile);
  if (!profile) return fail("args", fmt::format("there is no profile '{}': v1.1 or legacy", o.profile));
  const auto line = base::trim(task);
  Result<Task> t = fail("args", "the task is empty");
  if (line.starts_with('{')) {
    const auto j = nlohmann::json::parse(line, nullptr, false);
    t = j.is_discarded() ? Result<Task>(fail("args", "the task is no JSON")) : task_from_json(j);
  } else if (!line.empty()) {
    t = parse_task(line);
  }
  if (!t) return std::unexpected(t.error());
  if (const auto wrong = check_task(b.schema().words, *t); !wrong.empty()) return fail("args", base::join(wrong, "\n"));
  if (!o.why.empty()) {
    const auto& a = b.assembly();
    const auto [first, last] = a.of(o.why);
    if (first == last) {
      const auto at = part_named(a, o.why);
      return at ? Result<std::string>(why_text(b.schema().words, b.subjects(), *t, *at, *profile)) : std::unexpected(at.error());
    }
    std::string out;
    for (auto i = first; i < last; ++i) out += why_text(b.schema().words, b.subjects(), *t, i, *profile);
    return out;
  }
  const auto r = search(b.schema().words, b.subjects(), *t, *profile);
  return o.json ? base::dump_json(to_json(r, b.subjects(), {o.top}), 2) + "\n" : to_text(r, b.subjects(), {o.top});
}

Result<std::string> slice_text(const Book& b, std::string_view part, int budget) {
  const auto at = part_named(b.assembly(), part);
  if (!at) return std::unexpected(at.error());
  SliceOptions o;
  o.budget = budget;
  return slice_of(b.assembly(), *at, o).text;
}

std::string words_text(const project::Words& words, std::string_view about) {
  const auto& d = words.own();
  const auto key = base::to_lower(about);
  std::set<std::string> wanted;
  auto hit = [&](const std::string& name, const std::string& desc) { return base::contains(base::to_lower(name), key) || base::contains(base::to_lower(desc), key); };
  if (!key.empty()) {
    std::vector<std::string> open;
    for (const auto& w : d.words) {
      if (hit(w.name, w.desc)) open.push_back(w.name);
    }
    while (!open.empty()) {
      const auto name = std::move(open.back());
      open.pop_back();
      const auto* w = words.find(name);
      if (w == nullptr || !wanted.insert(name).second) continue;
      open.insert(open.end(), w->is.begin(), w->is.end());
      open.insert(open.end(), w->of.begin(), w->of.end());
    }
  }
  std::string out;
  if (key.empty()) {
    out += "predicates (in: it handles any X, out: what it makes is an X, inv: exactly this word)\n" + predicates_text(words);
  }
  auto list = [](const char* name, const std::vector<std::string>& of) { return of.empty() ? std::string() : fmt::format(" {}={}", name, base::join(of, ",")); };
  for (const bool condition : {false, true}) {
    std::string lines;
    for (const auto& w : d.words) {
      if (w.condition != condition || (!key.empty() && !wanted.contains(w.name))) continue;
      lines += fmt::format("  {}{}{}{} {}\n", w.name, list("is", w.is), list("of", w.of), list("not", w.excludes), base::quote(w.desc));
    }
    if (!lines.empty()) out += (condition ? "conditions\n" : "types\n") + lines;
  }
  std::string areas, rules;
  for (const auto& x : d.areas) {
    if (key.empty() || hit(x.name, x.desc)) areas += fmt::format("  {} {}\n", x.name, base::quote(x.desc));
  }
  for (const auto& r : d.rules) {
    if (!key.empty()) break;
    std::vector<std::string> expect;
    for (const auto& c : r.expect) expect.push_back(c.str());
    rules += fmt::format("  {} {} => {} {}\n", r.id, r.when.str(), base::join(expect, " "), base::quote(r.desc));
  }
  if (!areas.empty()) out += "areas\n" + areas;
  if (!rules.empty()) out += "rules\n" + rules;
  return out.empty() ? "no word of the dictionary has '" + std::string(about) + "' in it\n" : out;
}

}  // namespace kk::guarantees
