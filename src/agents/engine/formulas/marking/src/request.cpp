#include "request.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/model.hpp"
#include "kk/project/words.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

constexpr std::string_view kWord = "[a-z][a-z0-9_]*";
constexpr std::size_t kNames = 200;  // more functions than this and a server takes long to make a grammar of them
constexpr std::array kIssues = {"too_weak", "too_strong", "wrong_role", "wrong_condition", "missing", "wrong_need"};

json text(const char* what) { return {{"type", "string"}, {"description", what}}; }
json names(const char* what) { return {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", what}}; }
json list_of(json properties, std::vector<std::string> required, const char* what) {
  return {{"type", "array"}, {"description", what}, {"items", {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)}}}};
}

json held(std::string pattern) { return {{"type", "string"}, {"pattern", "^" + std::move(pattern) + "$"}}; }
json one_of(const std::vector<std::string>& names) { return {{"type", "string"}, {"enum", names}}; }
json lists(json item) { return {{"type", "array"}, {"items", std::move(item)}}; }
json only(json properties, std::vector<std::string> required = {}) {
  return {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)}, {"additionalProperties", false}};
}

// "((builds|reads)\(W\)|(displays)\(W, W\))( @W)*": every claim of these predicates, whatever its words are.
std::string claim_form(const project::Words& words) {
  std::map<std::size_t, std::vector<std::string>> by_count;
  for (const auto* p : words.predicates()) by_count[p->roles.size()].push_back(p->name);
  std::vector<std::string> forms;
  for (const auto& [count, names] : by_count) {
    forms.push_back(fmt::format("({})\\({}\\)", base::join(names, "|"), base::join(std::vector<std::string>(count, std::string(kWord)), ", ")));
  }
  return fmt::format("({})( @{})*", base::join(forms, "|"), kWord);
}

// "G1", "G1 and G3"
std::string ids_of(const std::vector<const project::Give*>& gives) {
  std::vector<std::string> ids;
  for (const auto* g : gives) ids.push_back(fmt::format("G{}", g->id));
  return base::join(ids, ", ");
}

// The functions under the guarantees that are behind; with new code that shows nothing yet, that too.
std::vector<std::size_t> changed_units(const guarantees::Assembly& a, std::size_t part, const guarantees::Behind& old) {
  std::set<std::size_t> out;
  for (const auto* g : old.claims) {
    const auto e = guarantees::evidence_of(a, part, *g);
    out.insert(e.units.begin(), e.units.end());
  }
  if (old.rest) {
    std::set<std::size_t> spoken;
    for (const auto* g : a.parts[part].gives) {
      const auto e = guarantees::evidence_of(a, part, *g);
      spoken.insert(e.units.begin(), e.units.end());
    }
    for (const auto u : a.parts[part].units) {
      if (!spoken.contains(u)) out.insert(u);
    }
  }
  return {out.begin(), out.end()};
}

}  // namespace

Tool formula_tool() {
  const json schema = {
      {"type", "object"},
      {"properties",
       {{"gives", list_of({{"id", text("of a guarantee that is there and changes: G2")},
                           {"claim", text("builds(fse_table) @multi_block")},
                           {"evidence", names("functions of this part that show it")},
                           {"inner", {{"type", "boolean"}, {"description", "true: how it works inside, nothing a caller relies on"}}},
                           {"rely", text("what it rests on: A1 & G2, or the claims themselves")},
                           {"doubt", text("why the code looks wrong against what is meant")}},
                          {"claim"}, "what a caller can rely on")},
        {"needs", list_of({{"id", text("of a need that is there and changes: A1")},
                           {"claim", text("what this part relies on, in the words of who gives it")},
                           {"by", text("outside: the environment or the user gives it; else leave it out")}},
                          {"claim"}, "what it relies on from the parts around it")},
        {"words", list_of({{"name", text("lower_case_name")},
                           {"kind", {{"type", "string"}, {"enum", {"type", "cond", "area"}}}},
                           {"is", names("the wider words it is a kind of")},
                           {"of", names("what it is a part of")},
                           {"not", names("conditions it cannot hold together with")},
                           {"text", text("one line: what it means")}},
                          {"name", "text"}, "words the claims use and the dictionary lacks")},
        {"defines", names("areas it is the source of truth for")},
        {"implements", names("areas it realises")},
        {"holds", names("guarantees whose code changed and that are still true: G1")},
        {"gone", names("lines of the formula that are no longer true: G3, A1")},
        {"whole", {{"type", "boolean"}, {"description", "false: only what changes is said, the rest of the formula stays"}}}}}};
  return {"formula", "Finish: the formula of the part.", schema.dump()};
}

Tool formula_tool(const guarantees::Assembly& a, std::size_t part, bool partly) {
  const auto& p = a.parts[part];
  std::vector<std::string> functions, gives, needs;
  for (const auto u : p.units) functions.push_back(a.graph->units[u].name);
  for (const auto* g : p.gives) gives.push_back(fmt::format("G{}", g->id));
  for (const auto* n : p.needs) needs.push_back(fmt::format("A{}", n->id));
  const json any = {{"type", "string"}}, claim = held(claim_form(a.schema->words)), word = held(std::string(kWord));
  auto shown = lists(functions.empty() || functions.size() > kNames ? any : one_of(functions));
  shown["minItems"] = 1;
  json give = {{"claim", claim}, {"evidence", std::move(shown)}, {"inner", {{"type", "boolean"}}}, {"rely", held("[GA0-9&|() ]+")}, {"doubt", any}};
  json need = {{"claim", claim}, {"by", one_of({"outside"})}};
  json all = {{"words", lists(only({{"name", word}, {"kind", one_of({"type", "cond", "area"})}, {"is", lists(word)}, {"of", lists(word)}, {"not", lists(word)}, {"text", any}}, {"name", "kind", "text"}))},
              {"defines", lists(word)},
              {"implements", lists(word)}};
  std::vector<std::string> of_give = {"claim", "evidence"};
  if (partly) {  // a line that is there keeps what is not said of it
    of_give.pop_back();
    all["whole"] = {{"type", "boolean"}, {"enum", json::array({false})}};
    if (!gives.empty()) {
      give["id"] = one_of(gives);
      all["holds"] = lists(one_of(gives));
    }
    if (!needs.empty()) need["id"] = one_of(needs);
    auto lines = gives;
    lines.insert(lines.end(), needs.begin(), needs.end());
    if (!lines.empty()) all["gone"] = lists(one_of(lines));
  }
  all["gives"] = lists(only(std::move(give), std::move(of_give)));
  all["needs"] = lists(only(std::move(need), {"claim"}));
  auto tool = formula_tool();
  tool.narrow_json = only(std::move(all)).dump();
  return tool;
}

Tool remarks_tool() {
  const json schema = {{"type", "object"},
                       {"properties",
                        {{"remarks", list_of({{"claim", text("G1, A2 or new")},
                                              {"issue", {{"type", "string"}, {"enum", kIssues}}},
                                              {"suggestion", text("what it should say, and which function shows it")}},
                                             {"claim", "issue", "suggestion"}, "empty when the formula is good")}}},
                       {"required", {"remarks"}}};
  return {"remarks", "Finish: what is wrong with the formula.", schema.dump()};
}

bool known_issue(const std::string& issue) { return std::ranges::find(kIssues, issue) != kIssues.end(); }

std::string claims_of(const guarantees::PartNode& p) {
  std::string out;
  for (const auto* g : p.gives) out += fmt::format("G{} {}{}\n", g->id, g->claim.str(), g->evidence.empty() ? "" : " ev=" + base::join(g->evidence, ","));
  for (const auto* n : p.needs) out += fmt::format("A{} {}\n", n->id, n->claim.str());
  return out;
}

Request request_for(const guarantees::Assembly& a, std::size_t part, const guarantees::Behind* old, int budget) {
  const auto& p = a.parts[part];
  guarantees::SliceOptions o;
  o.budget = budget;
  if (old != nullptr) o.only = changed_units(a, part, *old);
  Request out;
  out.partly = old != nullptr;
  out.code_tokens = static_cast<int>(base::estimate_tokens(guarantees::code_of(a, o.only.empty() ? p.units : o.only)));
  if (old != nullptr) {
    if (!old->claims.empty()) out.text = fmt::format("The code under {} changed. ", ids_of(old->claims));
    if (old->rest) out.text += old->claims.empty() ? "Code of the part that shows none of its guarantees changed or is new. " : "Other code of the part changed or is new too. ";
    out.text += "You see it below, the rest of the part by the heads of its functions. Answer with \"whole\": false: name in \"holds\" the guarantees that are still "
                "true, change the others under their id, put what is no longer true into \"gone\", and add what is new and a caller can rely on. What you do not name "
                "stays as it is.\n";
  } else {
    out.text = fmt::format("Write the formula of the part {}.\n", p.id());
  }
  std::string promises;
  for (const auto& i : p.card->invs) promises += "- " + i.text + "\n";
  if (!promises.empty()) out.text += fmt::format("--- what the card of {} promises (of the whole block)\n{}", p.block, promises);
  out.text += "--- the part\n" + guarantees::slice_of(a, part, o).text;
  out.text += "--- the words there are\n" + guarantees::words_near(a, part);
  return out;
}

}  // namespace kk::agents
