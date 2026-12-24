// The formulas there are as lessons (docs/adr/0097). The project is taken back to where only the parts asked about before had their
// formula, the question is put as the marker gets it there, the answer is made of the lines of the card. Every answer is given to the
// writer of the cards then: what does not come back as it was is no lesson.
#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/asking.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/marking.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/types.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/rely.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/words.hpp"
#include "order.hpp"
#include "request.hpp"

namespace kk::agents {

using guarantees::Assembly;
using json = nlohmann::json;

namespace {

constexpr std::array<std::string_view, 3> kTrust = {"code", "test", "human"};  // each more than the one before it
constexpr int kFolds = 10;

// What the dictionary has to know before a formula can be written.
struct Vocabulary {
  std::set<std::string> words, areas;

  // The words of the claims with those they are said by; the areas of a card that is one part, for of others nobody knows whose they are.
  void add(const Assembly& a, std::size_t part) {
    const auto& p = a.parts[part];
    std::vector<std::string> open;
    auto say = [&](const project::Claim& c) {
      open.insert(open.end(), c.args.begin(), c.args.end());
      open.insert(open.end(), c.when.begin(), c.when.end());
    };
    for (const auto* g : p.gives) say(g->claim);
    for (const auto* n : p.needs) say(n->claim);
    while (!open.empty()) {
      const auto* w = a.schema->words.find(open.back());
      open.pop_back();
      if (w == nullptr || !words.insert(w->name).second) continue;
      for (const auto* list : {&w->is, &w->of, &w->excludes}) open.insert(open.end(), list->begin(), list->end());
    }
    if (p.card->parts.size() != 1) return;
    for (const auto& x : p.card->areas) {
      areas.insert(x.defines.begin(), x.defines.end());
      areas.insert(x.implements.begin(), x.implements.end());
    }
  }
};

// The project when only the parts `told` had their formula. A word is there when no formula uses it or one that is told does.
project::Schema taken_back(const Assembly& a, const std::set<std::size_t>& told) {
  Vocabulary known, later;
  for (std::size_t i = 0; i < a.parts.size(); ++i) (told.contains(i) ? known : later).add(a, i);
  auto out = *a.schema;
  for (auto& b : out.blocks) {
    auto untold = [&](const std::string& part) {
      const auto i = a.find(b.id, part);
      return !i || !told.contains(*i);
    };
    std::erase_if(b.gives, [&](const project::Give& g) { return untold(g.part); });
    std::erase_if(b.needs, [&](const project::Need& n) { return untold(n.part); });
    std::erase_if(b.proofs, [&](const project::Proof& p) { return untold(p.part); });
  }
  auto dict = out.words.own();
  std::erase_if(dict.areas, [&](const project::Area& x) { return later.areas.contains(x.name) && !known.areas.contains(x.name); });
  std::erase_if(dict.words, [&](const project::Word& w) { return later.words.contains(w.name) && !known.words.contains(w.name); });
  for (bool again = true; again;) {  // nor a word that is said by one that is not there
    std::set<std::string> there;
    for (const auto& w : dict.words) there.insert(w.name);
    auto lacks = [&](const std::vector<std::string>& names) { return std::ranges::any_of(names, [&](const std::string& n) { return !there.contains(n); }); };
    again = std::erase_if(dict.words, [&](const project::Word& w) { return lacks(w.is) || lacks(w.of) || lacks(w.excludes); }) > 0;
  }
  out.words = project::Words(std::move(dict));
  return out;
}

std::string say_rely(const project::Rely& r, const std::map<std::string, std::string>& number, bool inside = false) {
  if (r.op == project::Rely::Op::Ref) return number.at(fmt::format("{}{}", r.ref.letter, r.ref.id));
  std::vector<std::string> args;
  for (const auto& x : r.args) args.push_back(say_rely(x, number, true));
  const auto out = base::join(args, r.op == project::Rely::Op::All ? " & " : " | ");
  return inside ? "(" + out + ")" : out;
}

// The formula of a part as a first answer says it, to somebody who has the words `there`: its lines numbered anew, the evidence by the
// names the functions have. nullopt: a line rests on one of another part, which an answer cannot name.
std::optional<json> answer_of(const Assembly& a, std::size_t part, const project::Words& there) {
  const auto& p = a.parts[part];
  std::map<std::string, std::string> number;
  json out = json::object();
  auto next = [&](char letter, int id, const char* list) { number.emplace(fmt::format("{}{}", letter, id), fmt::format("{}{}", letter, out[list].size() + 1)); };
  for (const auto* n : p.needs) {
    next('A', n->id, "needs");
    json x = {{"claim", n->claim.str()}};
    if (n->by == "outside") x["by"] = n->by;  // whoever else meets it the program finds
    out["needs"].push_back(std::move(x));
  }
  for (const auto* g : p.gives) {
    next('G', g->id, "gives");
    json x = {{"claim", g->claim.str()}, {"evidence", json::array()}};
    for (const auto u : guarantees::evidence_of(a, part, *g).units) x["evidence"].push_back(a.graph->units[u].name);
    if (g->inner) x["inner"] = true;
    if (!g->doubt.empty()) x["doubt"] = g->doubt;
    out["gives"].push_back(std::move(x));
  }
  for (std::size_t i = 0; i < p.gives.size(); ++i) {
    if (p.gives[i]->rely.empty()) continue;
    const auto r = project::parse_rely(p.gives[i]->rely, p.name);
    if (!r || std::ranges::any_of(r->refs(), [&](const project::ClaimRef& x) {
          return !(x.block.empty() || x.block == p.block) || x.part != p.name || !number.contains(fmt::format("{}{}", x.letter, x.id));
        })) {
      return std::nullopt;
    }
    out["gives"][i]["rely"] = say_rely(*r, number);
  }
  Vocabulary uses;
  uses.add(a, part);
  for (const auto& w : a.schema->words.own().words) {
    if (!uses.words.contains(w.name) || there.find(w.name) != nullptr) continue;
    json x = {{"name", w.name}, {"kind", w.condition ? "cond" : "type"}, {"text", w.desc}};
    if (!w.is.empty()) x["is"] = w.is;
    if (!w.of.empty()) x["of"] = w.of;
    if (!w.excludes.empty()) x["not"] = w.excludes;
    out["words"].push_back(std::move(x));
  }
  for (const auto& x : a.schema->words.own().areas) {
    if (uses.areas.contains(x.name) && !there.has_area(x.name)) out["words"].push_back({{"name", x.name}, {"kind", "area"}, {"text", x.desc}});
  }
  if (p.card->parts.size() == 1) {
    for (const auto& x : p.card->areas) {
      for (const auto& name : x.defines) out["defines"].push_back(name);
      for (const auto& name : x.implements) out["implements"].push_back(name);
    }
  }
  return out;
}

// An answer with its words in one order: the writer puts new ones into the dictionary as it likes.
json in_order(json answer) {
  if (const auto words = answer.find("words"); words != answer.end()) {
    std::sort(words->begin(), words->end(), [](const json& a, const json& b) { return a.at("name").get_ref<const std::string&>() < b.at("name").get_ref<const std::string&>(); });
  }
  return answer;
}

// Whoever vouches for the least of its guarantees, as in kTrust. What a part relies on nothing checks.
std::size_t trust_of(const guarantees::PartNode& p) {
  std::size_t least = p.gives.empty() ? 0 : kTrust.size() - 1;
  for (const auto* g : p.gives) {
    const auto at = std::ranges::find(kTrust, std::string_view(g->trust));
    least = std::min(least, at == kTrust.end() ? 0 : static_cast<std::size_t>(at - kTrust.begin()));
  }
  return least;
}

class Lessons {
 public:
  Lessons(Desk& desk, const Assembly& a, std::size_t trust) : desk_(desk), a_(a), trust_(trust) {
    const auto tool = formula_tool();
    rule_ = models::answer_rule({tool.name, tool.description, tool.schema_json, false});
    for (const auto& b : guarantees::behind(a)) behind_.insert(b.part);
    for (const auto& r : desk.idx->runs()) {
      if (r.role == "marker") model_[r.block] = r.model;  // the last one stays
    }
  }

  // Of the formulas of the whole project those of `asked`: the others are what the later ones see around them.
  void make(const std::set<std::size_t>& asked) {
    std::set<std::size_t> marked, told;
    for (std::size_t i = 0; i < a_.parts.size(); ++i) {
      if (has_formula(a_.parts[i])) marked.insert(i);
      else if (asked.contains(i)) leave("without a formula", i);
    }
    for (const auto& wave : waves_of(a_, std::move(marked))) {
      std::vector<std::size_t> fit;
      std::ranges::copy_if(wave, std::back_inserter(fit), [&](std::size_t i) { return asked.contains(i) && fits(i); });
      if (!fit.empty()) ask(fit, told);
      told.insert(wave.begin(), wave.end());
    }
  }

  [[nodiscard]] const std::string& lines() const { return lines_; }
  [[nodiscard]] std::string text(const std::string& file) const {
    std::string out = count_ == 0 ? "no lesson, no file is written\n" : fmt::format("{} lesson{} in {}: ~{} tokens of questions, ~{} of answers", count_, count_ == 1 ? "" : "s", file, models::short_count(questions_), models::short_count(answers_));
    if (count_ > 0) {
      std::vector<std::string> by;
      for (const auto& [model, n] : by_) by.push_back(fmt::format("{} {}", model.empty() ? "nobody a run tells of" : model, n));
      out += "; the formulas are by " + base::join(by, ", ") + "\n";
    }
    if (!left_.empty()) out += "left out:\n";
    constexpr std::size_t kShown = 8;
    for (const auto& [why, ids] : left_) {
      const std::vector<std::string> some(ids.begin(), ids.begin() + static_cast<std::ptrdiff_t>(std::min(kShown, ids.size())));
      out += fmt::format("  {} {}: {}{}\n", ids.size(), why, base::join(some, ", "), ids.size() > kShown ? fmt::format(" and {} more", ids.size() - kShown) : "");
    }
    if (count_ > 0) out += "The file holds code of this project. Whether a model may learn from the answers of another one is up to the terms of whoever gave them (docs/own-model.md).\n";
    return out;
  }

 private:
  void leave(const std::string& why, std::size_t part) {
    auto it = std::ranges::find(left_, why, &std::pair<std::string, std::vector<std::string>>::first);
    if (it == left_.end()) it = left_.insert(left_.end(), {why, {}});
    it->second.push_back(a_.parts[part].id());
  }

  bool fits(std::size_t i) {
    const auto& p = a_.parts[i];
    const auto on_paper = [&](const project::Give* g) { return g->trust == "requirement" || guarantees::evidence_of(a_, i, *g).units.empty(); };
    if (std::ranges::any_of(p.gives, on_paper)) leave("that stand on a document", i);
    else if (behind_.contains(i)) leave("whose code changed since (karkas spec mark --behind)", i);
    else if (trust_of(p) < trust_) leave(trust_ == 1 ? "whose guarantees neither tests nor a human vouch for (--trust code takes them)" : "whose guarantees no human vouches for", i);
    else return true;
    return false;
  }

  void ask(const std::vector<std::size_t>& parts, const std::set<std::size_t>& told) {
    edit::Marks then(taken_back(a_, told), *a_.graph, edit::Marks::Disk::Hold);
    const auto there = then.schema().words;
    const auto system = desk_.prompt("marker", {{"predicates", guarantees::predicates_text(there)}}) + "\n\n" + rule_;
    const auto budget = desk_.cfg.spec.slice_tokens;
    std::vector<Request> questions;
    for (const auto i : parts) questions.push_back(request_for(then.assembly(), *then.assembly().find(a_.parts[i].id()), nullptr, budget));
    for (std::size_t k = 0; k < parts.size(); ++k) {
      const auto i = parts[k];
      if (questions[k].code_tokens > budget) {
        leave("larger than [spec] slice_tokens", i);
        continue;
      }
      const auto answer = answer_of(a_, i, there);
      if (!answer) {
        leave("that rest on a line of another part", i);
        continue;
      }
      if (const auto why = refused(then, i, *answer, there); !why.empty()) {
        leave("an answer cannot give (" + why + ")", i);
        continue;
      }
      write(i, system, questions[k].text, base::dump_json(*answer));
    }
  }

  // What the writer of the cards has against the answer, or how what it writes differs from the card.
  std::string refused(edit::Marks& then, std::size_t i, const json& answer, const project::Words& there) {
    const auto id = a_.parts[i].id();
    const auto d = edit::draft_from_json(answer);
    if (!d) return d.error().message;
    const auto r = then.write_formula(id, *d);
    if (!r) return r.error().message;
    if (!r->problems.empty()) return r->problems.front();
    const auto back = answer_of(then.assembly(), *then.assembly().find(id), there);
    return back && in_order(*back) == in_order(answer) ? "" : "it would be written otherwise";
  }

  void write(std::size_t i, const std::string& system, const std::string& question, const std::string& answer) {
    const auto& p = a_.parts[i];
    const auto& project = a_.schema->project.name;
    const auto known = model_.find(p.block);
    const auto model = known == model_.end() ? std::string() : known->second;
    auto said = [](const char* who, const std::string& what) { return json{{"role", who}, {"content", what}}; };
    const json lesson = {{"messages", {said("system", system), said("user", question), said("assistant", answer)}},
                         {"karkas",
                          {{"project", project},
                           {"part", p.id()},
                           {"trust", kTrust.at(trust_of(p))},
                           {"model", model},
                           {"fold", base::fnv1a64(project + ":" + p.block) % kFolds}}}};  // the parts of a block in one: they show each other's code
    lines_ += base::dump_json(lesson) + "\n";
    ++count_;
    ++by_[model];
    questions_ += static_cast<std::int64_t>(base::estimate_tokens(system) + base::estimate_tokens(question));
    answers_ += static_cast<std::int64_t>(base::estimate_tokens(answer));
  }

  Desk& desk_;
  const Assembly& a_;
  std::size_t trust_;
  std::string rule_;
  std::set<std::size_t> behind_;
  std::map<std::string, std::string> model_;  // who wrote the formulas of a block last
  std::string lines_;
  int count_ = 0;
  std::map<std::string, int> by_;
  std::int64_t questions_ = 0, answers_ = 0;
  std::vector<std::pair<std::string, std::vector<std::string>>> left_;  // the reason and the parts
};

Result<std::set<std::size_t>> parts_of(const Assembly& a, const std::string& what) {
  std::set<std::size_t> out;
  if (base::contains(what, ":")) {
    const auto at = guarantees::part_named(a, what);
    if (!at) return std::unexpected(at.error());
    out.insert(*at);
    return out;
  }
  if (!what.empty() && a.schema->find(what) == nullptr) return fail("not_found", fmt::format("there is no block '{}'", what));
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    if (what.empty() || a.parts[i].block == what || project::Schema::is_under(what, a.parts[i].block)) out.insert(i);
  }
  return out;
}

}  // namespace

Result<std::string> lessons(Desk& desk, const LessonOptions& o) {
  const auto trust = std::ranges::find(kTrust, std::string_view(o.trust));
  if (trust == kTrust.end()) return fail("args", fmt::format("trust is code, test or human, not '{}'", o.trust));
  const auto marks = open_marks(desk, edit::Marks::Disk::Hold);
  if (!marks) return std::unexpected(marks.error());
  const auto& a = (*marks)->assembly();
  const auto asked = parts_of(a, o.what);
  if (!asked) return std::unexpected(asked.error());
  Lessons all(desk, a, static_cast<std::size_t>(trust - kTrust.begin()));
  all.make(*asked);
  if (!all.lines().empty()) {
    if (auto r = base::write_file(o.file, all.lines()); !r) return std::unexpected(r.error());
  }
  return all.text(o.file);
}

}  // namespace kk::agents
