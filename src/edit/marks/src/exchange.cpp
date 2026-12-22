// The formulas as JSON cards (karkas.spec.card/1.1), written for other programs and read from them.
#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/claim.hpp"

namespace kk::edit {

using guarantees::Assembly;
using nlohmann::json;

namespace {

std::string span(const analysis::CodeSpan& s) { return fmt::format("{}:{}-{}", s.path, s.from, s.to); }

// Where a unit is written; its prototypes only when it has no body.
json spans(const analysis::Unit& u) {
  json out = json::array();
  for (const auto& s : u.at) {
    if (!s.prototype || u.at.front().prototype) out.push_back(span(s));
  }
  return out;
}

void append(json& to, const json& more) {
  for (const auto& x : more) to.push_back(x);
}

struct Lines {
  std::string path;
  int from = 0, to = 0;
};
// "src/a.cpp:10-20", "src/a.cpp:10"
std::optional<Lines> lines_of(const std::string& s) {
  const auto colon = s.rfind(':');
  if (colon == std::string::npos) return std::nullopt;
  Lines l;
  l.path = s.substr(0, colon);
  const char* at = s.data() + colon + 1;
  const char* end = s.data() + s.size();
  auto r = std::from_chars(at, end, l.from);
  if (r.ec != std::errc()) return std::nullopt;
  l.to = l.from;
  if (r.ptr != end) {
    if (*r.ptr != '-') return std::nullopt;
    r = std::from_chars(r.ptr + 1, end, l.to);
    if (r.ec != std::errc() || r.ptr != end) return std::nullopt;
  }
  return l;
}

// The functions of a block that stand on these lines; a class only where none of its functions does.
std::set<std::size_t> units_at(const Assembly& a, std::string_view block, const Lines& l) {
  std::set<std::size_t> out, wide;
  const auto [first, last] = a.graph->of(block);
  for (auto u = first; u < last; ++u) {
    const auto& unit = a.graph->units[u];
    for (const auto& s : unit.at) {
      if (s.path != l.path || s.from > l.to || s.to < l.from) continue;
      (unit.kind == "type" || unit.kind == "file" ? wide : out).insert(u);
    }
  }
  return out.empty() ? wide : out;
}

json words_of(const json& concepts) {
  json out = json::array();
  for (const auto& [name, x] : concepts.items()) {
    json w = x.is_object() ? x : json::object();
    w["name"] = name;
    if (!w.contains("desc") && !w.contains("text")) w["desc"] = name;
    out.push_back(std::move(w));
  }
  return out;
}

// The claim of an entry with its conditions: {"claim": "builds(table)", "when": ["multithread"]}.
std::string claim_of(const json& x) {
  auto claim = base::json_str(x, "claim");
  if (x.contains("when") && x["when"].is_array()) {
    for (const auto& w : x["when"]) {
      if (w.is_string()) claim += " @" + w.get<std::string>();
    }
  }
  return claim;
}

// "G2 & (A3 | A2)" with the claims the card means by them: identifiers are given anew.
std::string by_claims(const std::string& rely, const std::map<std::string, std::string>& claims) {
  std::string out, word;
  for (const char c : rely + " ") {
    if (std::string_view(" \t&|()").find(c) == std::string_view::npos) {
      word += c;
      continue;
    }
    const auto it = claims.find(word);
    out += (it == claims.end() ? word : it->second) + c;
    word.clear();
  }
  return std::string(base::trim(out));
}

// One card as drafts of the parts it speaks of: a card of a whole block falls to its parts by the evidence.
std::map<std::size_t, json> parts_of_card(const Assembly& a, const json& card, std::pair<std::size_t, std::size_t> range, std::vector<std::string>& problems, const std::string& who) {
  std::map<std::size_t, json> out;
  const auto block = a.parts[range.first].block;
  const auto empty = json{{"gives", json::array()}, {"needs", json::array()}};
  const bool one = range.second - range.first == 1;
  std::map<std::string, std::string> claims;
  for (const char* list : {"provides", "assumes"}) {
    for (const auto& x : card.value(list, json::array())) {
      if (const auto id = base::json_str(x, "id"); !id.empty()) claims.emplace(id, claim_of(x));
    }
  }
  for (const auto& g : card.value("provides", json::array())) {
    if (!g.is_object()) continue;
    json give = g;
    give.erase("id");  // identifiers are given by the program
    give.erase("source");
    if (g.contains("src") && g["src"] == "requirement") give["source"] = "requirement";
    const auto claim = claim_of(g);
    give["claim"] = claim;
    if (g.contains("rely") && g["rely"].is_string()) give["rely"] = by_claims(g["rely"].get<std::string>(), claims);
    std::set<std::string> names;
    std::map<std::size_t, int> votes;
    auto vote = [&](std::size_t u) {
      names.insert(a.graph->units[u].name);
      ++votes[a.of_unit[u]];
    };
    for (const auto& e : g.contains("evidence") && g["evidence"].is_array() ? g["evidence"] : json::array()) {
      if (!e.is_string()) continue;
      const auto text = e.get<std::string>();
      const auto l = lines_of(text);
      const auto at = l ? units_at(a, block, *l) : std::set<std::size_t>{};
      for (const auto u : at) vote(u);
      if (!at.empty()) continue;
      if (const auto u = a.graph->find(block, text)) vote(*u);
      else names.insert(text);
    }
    std::size_t part = range.first;
    int most = 0;
    for (const auto& [p, n] : votes) {
      if (n > most) std::tie(part, most) = std::pair(p, n);
    }
    if (part < range.first || part >= range.second || (most == 0 && !one)) {
      problems.push_back(fmt::format("{}: {} was left out, its evidence is in none of the parts the card speaks of", who, claim));
      continue;
    }
    // Evidence in another part would be refused: the part that shows most of it keeps what is its own.
    give["evidence"] = json::array();
    for (const auto& n : names) {
      const auto u = a.graph->find(block, n);
      if (!u || a.of_unit[*u] == part) give["evidence"].push_back(n);
    }
    auto& draft = out.try_emplace(part, empty).first->second;
    draft["gives"].push_back(std::move(give));
  }
  if (out.empty() && one && !card.value("assumes", json::array()).empty()) out.emplace(range.first, empty);
  for (const auto& n : card.value("assumes", json::array())) {
    if (!n.is_object()) continue;
    json need = n;
    need.erase("id");
    need["claim"] = claim_of(n);
    for (auto& [_, draft] : out) draft["needs"].push_back(need);
  }
  return out;
}

}  // namespace

json cards_to_json(const Assembly& a) {
  json out = json::array();
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto& p = a.parts[i];
    json c = {{"schema", "karkas.spec.card/1.1"}, {"block", p.id()}, {"title", p.card->purpose.value}, {"state", guarantees::state_of(p)}};
    c["scope"] = json::array();
    std::set<std::string> flows;
    for (const auto u : p.units) {
      append(c["scope"], spans(a.graph->units[u]));
      flows.insert(a.graph->units[u].flows.begin(), a.graph->units[u].flows.end());
    }
    c["areas"] = {{"defines", json::array()}, {"implements", json::array()}};
    for (const auto& x : p.card->areas) {
      append(c["areas"]["defines"], json(x.defines));
      append(c["areas"]["implements"], json(x.implements));
    }
    c["flows"] = json::array();
    for (const auto& f : flows) {
      const auto colon = f.find(':');
      c["flows"].push_back({{"kind", f.substr(0, colon)}, {"name", colon == std::string::npos ? "" : f.substr(colon + 1)}});
    }
    c["provides"] = json::array();
    for (const auto* g : p.gives) {
      auto bare = g->claim;
      bare.when.clear();
      json x = {{"id", fmt::format("G{}", g->id)}, {"claim", bare.str()}, {"when", g->claim.when}, {"kind", g->inner ? "impl" : "requirement"}, {"src", g->trust}};
      x["evidence"] = json::array();
      const auto e = guarantees::evidence_of(a, i, *g);
      for (const auto u : e.units) append(x["evidence"], spans(a.graph->units[u]));
      if (e.units.empty()) x["evidence"] = g->evidence;
      if (!g->rely.empty()) x["rely"] = g->rely;
      if (!g->doubt.empty()) x["doubt"] = g->doubt;
      if (g->kill >= 0) x["kill_rate"] = g->kill;
      c["provides"].push_back(std::move(x));
    }
    c["assumes"] = json::array();
    for (const auto& s : a.support) {
      if (s.part != i) continue;
      json x = {{"id", fmt::format("A{}", s.need->id)}, {"claim", s.need->claim.str()}, {"met", guarantees::to_string(s.met)}};
      if (!s.need->by.empty()) x["by"] = s.need->by;
      x["suppliers"] = json::array();
      for (const auto& [part, give] : s.by) x["suppliers"].push_back(fmt::format("{}.G{}", a.parts[part].id(), give->id));
      c["assumes"].push_back(std::move(x));
    }
    out.push_back(std::move(c));
  }
  return out;
}

ImportResult import_cards(Marks& marks, const json& j) {
  ImportResult out;
  const json cards = j.is_object() && j.contains("cards") ? j["cards"] : j;
  if (!cards.is_array() || cards.empty()) {
    out.problems.emplace_back("there is no card: a list of cards is expected, or an object with \"cards\" and \"concepts\"");
    return out;
  }
  const json words = j.is_object() && j.contains("concepts") && j["concepts"].is_object() ? words_of(j["concepts"]) : json::array();
  for (const auto& card : cards) {
    const std::string who = card.is_object() && card.contains("block") && card["block"].is_string() ? card["block"].get<std::string>() : std::string();
    const auto& a = marks.assembly();
    const auto range = a.of(std::string_view(who).substr(0, who.rfind(':')));
    std::pair<std::size_t, std::size_t> named = range;
    if (who.find(':') != std::string::npos) {
      const auto at = a.find(who);
      named = at ? std::pair(*at, *at + 1) : std::pair<std::size_t, std::size_t>(0, 0);
    }
    if (who.empty() || named.first == named.second) {
      out.problems.push_back(fmt::format("{}: there is no such block or part with code", who.empty() ? "a card without a name" : who));
      continue;
    }
    if ((card.contains("provides") && !card["provides"].is_array()) || (card.contains("assumes") && !card["assumes"].is_array())) {
      out.problems.push_back(fmt::format("{}: provides and assumes must be lists", who));
      continue;
    }
    // Every write makes a new assembly: the parts are remembered by name.
    std::vector<std::pair<std::string, json>> drafts;
    for (auto& [part, draft] : parts_of_card(a, card, named, out.problems, who)) drafts.emplace_back(a.parts[part].id(), std::move(draft));
    for (auto& [id, draft] : drafts) {
      draft["words"] = words;
      auto d = draft_from_json(draft);
      const auto r = d ? marks.write_formula(id, *d) : Result<MarkResult>(std::unexpected(d.error()));
      if (!r) out.problems.push_back(fmt::format("{}: {}", id, r.error().message));
      else if (!r->problems.empty()) out.problems.push_back(fmt::format("{}: {}", id, base::join(r->problems, "; ")));
      else out.written.push_back(id);
    }
  }
  return out;
}

}  // namespace kk::edit
