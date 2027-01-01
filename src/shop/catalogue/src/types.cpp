#include "types.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <utility>

#include "kk/analysis/lexical.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::shop {

void put_types(Catalogue& c, std::string_view text, const std::string& file) {
  const auto records = project::parse_records(text, file);
  if (!records) return c.problems.push_back(records.error().str());
  for (const auto& rec : *records) {
    CommonType t{.id = rec.id};
    std::string wrong = rec.kind == "type" ? "" : fmt::format("{}:{}: here are only records @type", file, rec.line);
    for (const auto& line : rec.lines) {
      const auto said = project::free_text(line, file);
      const auto space = said ? said->find(' ') : std::string::npos;
      if (said && line.directive == "means") t.means = *said;
      else if (said && line.directive == "ru") t.ru = *said;
      else if (space != std::string::npos && line.directive == "form") t.forms[said->substr(0, space)] = std::string(base::trim(std::string_view(*said).substr(space)));
      else if (wrong.empty()) wrong = said ? fmt::format("{}:{}: expected: means <text>, ru <text> or form <language> <how it is written there>", file, line.line) : said.error().str();
    }
    if (wrong.empty() && t.means.empty()) wrong = fmt::format("{}:{}: what {} means is not said", file, rec.line, t.id);
    // The meaning of a type is the same for everybody: a folder adds types, it changes none.
    if (const auto* have = c.type(t.id); wrong.empty() && have != nullptr && have->means != t.means) wrong = fmt::format("{}: {} is known as \"{}\", here it is \"{}\"", file, t.id, have->means, t.means);
    if (!wrong.empty()) c.problems.push_back(wrong);
    else if (c.type(t.id) == nullptr) c.types.push_back(std::move(t));
  }
}

const CommonType* Catalogue::type(std::string_view id) const {
  const auto it = std::ranges::find(types, id, &CommonType::id);
  return it == types.end() ? nullptr : &*it;
}

// "in update.player point_down", "out update point_down", "turn point_up point_down flip_y", "turn color color_bytes to_bytes loses <what>".
VoidResult read_spoken(const project::Line& line, const std::string& file, Node& n) {
  const SourceLoc at{file, line.line, line.text_col};
  auto words = base::split_ws(line.text);
  if (line.directive == "turn") {
    if (words.size() < 3 || words.size() == 4 || (words.size() > 4 && words[3] != "loses")) return fail("S04", "expected: turn <type> <type> <function> [loses <what>]", at);
    n.turns.push_back({words[0], words[1], words[2], base::join(std::vector<std::string>(words.begin() + std::min<std::ptrdiff_t>(4, std::ssize(words)), words.end()), " ")});
    return {};
  }
  const auto dot = words.empty() ? std::string::npos : words[0].find('.');
  const bool in = line.directive == "in";
  if (words.size() != 2 || in == (dot == std::string::npos)) return fail("S04", in ? "expected: in <function>.<parameter> <type>" : "expected: out <function> <type>", at);
  n.speaks.push_back({words[0].substr(0, dot), in ? words[0].substr(dot + 1) : "", words[1]});
  return {};
}

void check_spoken(const Catalogue& c, const Node& n, std::vector<std::string>& out) {
  const auto known = [&](const std::string& type) {
    if (c.type(type) == nullptr) out.push_back(fmt::format("{} is no common type: karkas shop types", type));
  };
  const auto port = [&](const std::string& function) {
    const auto it = std::ranges::find(n.block->ports, function, &project::Port::name);
    if (it == n.block->ports.end()) out.push_back(fmt::format("the function {} of a common type has no fn line", function));
    return it == n.block->ports.end() ? nullptr : &*it;
  };
  for (const auto& s : n.speaks) {
    known(s.type);
    const auto* p = port(s.function);
    if (p != nullptr && !s.parameter.empty() && std::ranges::find(p->params, s.parameter) == p->params.end()) out.push_back(fmt::format("{} takes no {}", s.function, s.parameter));
  }
  for (const auto& t : n.turns) {
    known(t.from);
    known(t.to);
    (void)port(t.function);
  }
}

namespace {

// "Result<vector<Row>>" -> Row: the words of a type nobody knows without being told.
std::vector<std::string> unsaid_words(std::string_view type) {
  static const std::set<std::string, std::less<>> plain{
      "void", "nothing", "none", "None", "null", "undefined", "bool", "boolean", "int", "integer", "float", "double", "number", "size_t", "unsigned", "signed", "long", "short", "char", "byte",
      "text", "string", "str", "string_view", "bytes", "time", "seconds", "list", "vector", "array", "span", "set", "map", "pair", "tuple", "optional", "Result", "expected", "unique_ptr", "shared_ptr",
      "Promise", "std", "const", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t"};
  std::vector<std::string> out;
  std::string word;
  for (const char c : std::string(type) + " ") {
    if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || static_cast<unsigned char>(c) >= 0x80) {
      word += c;
      continue;
    }
    if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0])) == 0 && !plain.contains(word)) out.push_back(word);
    word.clear();
  }
  return out;
}

}  // namespace

namespace {

// Its C++ gives std::optional: there are times when nothing comes back.
bool may_give_nothing(const Node& n, const std::string& function) {
  static const auto* cpp = project::language_by_id("cpp");
  const std::regex given("\\boptional\\s*<[^;{}()]*>\\s+" + function + "\\s*\\(");
  return std::ranges::any_of(n.files, [&](const auto& file) { return file.first.starts_with("cpp/api/") && std::regex_search(analysis::code_parts(*cpp, file.second).code, given); });
}

}  // namespace

void check_answers(const Catalogue& c, const Node& n, std::vector<std::string>& out) {
  const auto noted = [&](const std::string& name) {  // "answer: ..." speaks of Answer too, the type of a header
    return std::ranges::any_of(n.block->notes, [&](const project::TextItem& t) {
      return base::to_lower(t.text).starts_with(base::to_lower(name) + ":") && !base::trim(std::string_view(t.text).substr(name.size() + 1)).empty();
    });
  };
  for (const auto& p : n.block->ports) {
    if (p.dir != project::PortDir::Fn || noted(p.name)) continue;
    if (std::ranges::any_of(n.speaks, [&](const Spoken& s) { return s.function == p.name && s.parameter.empty(); }) || std::ranges::contains(n.turns, p.name, &Turn::function)) continue;
    auto words = unsaid_words(p.ret);
    std::erase_if(words, [&](const std::string& w) { return c.type(w) != nullptr; });
    if (std::ranges::any_of(words, noted)) continue;
    if (words.empty()) {
      if (!base::contains(p.ret, "optional") && may_give_nothing(n, p.name)) out.push_back(fmt::format("{0} gives {1}, in C++ nothing as well: nobody says when (note {0}: … )", p.name, p.ret));
      continue;
    }
    // A word every language has says nothing of its own: the note speaks of the function.
    const auto& word = words.front();
    const bool common = word == "dict" || word == "object" || word == "any" || word == "Any" || word == "auto" || word == "json";
    out.push_back(fmt::format("{} gives {}: nobody says what is inside (note {}: {{ … }})", p.name, word, common ? p.name : word));
  }
}

namespace {

// The type of "point_up", of "camera_2d.update" or of "camera_2d.update.player".
Result<std::string> spoken_at(const Catalogue& c, const std::string& place) {
  const auto parts = base::split(place, '.');
  if (parts.size() == 1) {
    if (c.type(place) != nullptr) return place;
    std::vector<std::string> all;
    for (const auto& t : c.types) all.push_back(t.id);
    return fail("shop", fmt::format("{} is no common type; there are {}", place, base::join(all, ", ")));
  }
  const auto n = node_named(c, parts[0]);
  if (!n) return std::unexpected(n.error());
  const auto parameter = parts.size() > 2 ? parts[2] : "";
  std::vector<std::string> says;
  for (const auto& s : (*n)->speaks) {
    if (s.function == parts[1] && s.parameter == parameter) return s.type;
    says.push_back(s.function + (s.parameter.empty() ? "" : "." + s.parameter));
  }
  return fail("shop", fmt::format("{} names no common type for {}{}", parts[0], place.substr(parts[0].size() + 1),
                                  says.empty() ? ": read what it takes, karkas shop about " + parts[0] : ", but for " + base::join(says, ", ")));
}

}  // namespace

Result<Way> way(const Catalogue& c, const std::string& from, const std::string& to, const std::string& language) {
  const auto a = spoken_at(c, from), b = spoken_at(c, to);
  if (!a) return std::unexpected(a.error());
  if (!b) return std::unexpected(b.error());
  Way out{.from = *a, .to = *b, .steps = {}};
  // The cheapest way to each type; a step that loses something costs more than any way that loses nothing.
  using Cost = std::pair<std::size_t, std::size_t>;  // steps that lose something, steps
  std::map<std::string, std::pair<Cost, std::vector<Way::Step>>> best{{*a, {}}};
  for (std::size_t round = 0; round < c.types.size(); ++round) {
    for (const auto& n : c.nodes) {
      if (const auto l = n.languages(); !language.empty() && std::ranges::find(l, language) == l.end()) continue;
      for (const auto& t : n.turns) {
        const auto at = best.find(t.from);
        if (at == best.end()) continue;
        const Cost cost{at->second.first.first + (t.loses.empty() ? 0 : 1), at->second.first.second + 1};
        const auto there = best.find(t.to);
        if (there != best.end() && there->second.first <= cost) continue;
        auto steps = at->second.second;
        steps.push_back({&n, &t});
        best[t.to] = {cost, std::move(steps)};
      }
    }
  }
  const auto found = best.find(*b);
  if (found == best.end()) {
    return fail("shop", fmt::format("nobody turns {} into {}{}: a small block of yours with the line `turn {} {} <function>` does it, karkas shop pack keeps it for the next project", *a, *b,
                                    language.empty() ? "" : " in " + language, *a, *b));
  }
  out.steps = std::move(found->second.second);
  return out;
}

}  // namespace kk::shop
