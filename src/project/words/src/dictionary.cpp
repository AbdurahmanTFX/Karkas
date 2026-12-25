#include <fmt/format.h>

#include <algorithm>
#include <optional>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/project/words.hpp"

namespace kk::project {

namespace {

std::unexpected<Error> line_error(std::string_view file, const Line& l, int col, std::string message) {
  return kk::fail("S04", std::move(message), SourceLoc{std::string(file), l.line, col});
}

// "is=a,b": names, each an identifier.
Result<std::vector<std::string>> names(std::string_view file, const Line& l, const Token& t) {
  auto out = base::split(t.value, ',');
  for (const auto& n : out) {
    if (!base::is_ident(n)) return line_error(file, l, t.col, fmt::format("'{}' in {}= is no word ([a-z][a-z0-9_]*)", n, t.key));
  }
  return out;
}

struct LineReader {
  std::string_view file;
  const Line& l;
  std::vector<Token> t;
  std::string desc;

  // Every line ends with what it means, in quotes.
  VoidResult start() {
    auto tokens = tokenize(l, file);
    if (!tokens) return std::unexpected(tokens.error());
    t = std::move(*tokens);
    if (t.size() < 2 || t.back().kind != Token::Kind::Quoted || base::trim(t.back().text).empty()) {
      return line_error(file, l, l.text_col, fmt::format("'{}' ends with \"what it means\" in quotes", l.directive));
    }
    desc = t.back().text;
    t.pop_back();
    return {};
  }
  [[nodiscard]] std::unexpected<Error> bad(const Token& x, std::string message) const { return line_error(file, l, x.col, std::move(message)); }

  Result<std::string> name() {
    if (t[0].kind != Token::Kind::Word || !base::is_ident(t[0].text)) {
      return bad(t[0], fmt::format("'{}' expects a name ([a-z][a-z0-9_]*), got '{}'", l.directive, t[0].text));
    }
    return t[0].text;
  }
};

Result<Word> parse_word(std::string_view file, const Line& l) {
  LineReader r{file, l, {}, {}};
  if (auto ok = r.start(); !ok) return std::unexpected(ok.error());
  auto name = r.name();
  if (!name) return std::unexpected(name.error());
  Word w;
  w.name = *name;
  w.condition = l.directive == "cond";
  w.desc = r.desc;
  w.trivia = l.trivia;
  w.line = l.line;
  for (std::size_t i = 1; i < r.t.size(); ++i) {
    const auto& a = r.t[i];
    auto* into = a.kind != Token::Kind::Attr           ? nullptr
                 : a.key == "is"                       ? &w.is
                 : a.key == "of" && !w.condition       ? &w.of
                 : a.key == "not" && w.condition       ? &w.excludes
                                                       : nullptr;
    if (into == nullptr) {
      return r.bad(a, fmt::format("'{}' expects <name> {} \"what it means\", got '{}'", l.directive, w.condition ? "[is=] [not=]" : "[is=] [of=]", a.text));
    }
    auto n = names(file, l, a);
    if (!n) return std::unexpected(n.error());
    *into = std::move(*n);
  }
  return w;
}

Result<Predicate> parse_predicate(std::string_view file, const Line& l) {
  LineReader r{file, l, {}, {}};
  if (auto ok = r.start(); !ok) return std::unexpected(ok.error());
  auto head = r.t[0].kind == Token::Kind::Word ? parse_claim(r.t[0].text) : Result<Claim>(kk::fail("S04", ""));
  if (!head) return r.bad(r.t[0], fmt::format("'pred' expects <name>(in|out|inv, ...), for example {}(in)", r.t[0].text));
  Predicate p;
  p.name = head->pred;
  p.desc = r.desc;
  p.trivia = l.trivia;
  p.line = l.line;
  for (const auto& a : head->args) {
    if (a == "in") p.roles.push_back(ArgRole::In);
    else if (a == "out") p.roles.push_back(ArgRole::Out);
    else if (a == "inv") p.roles.push_back(ArgRole::Inv);
    else return r.bad(r.t[0], fmt::format("the role of an argument is in, out or inv, got '{}'", a));
  }
  for (std::size_t i = 1; i < r.t.size(); ++i) {
    if (r.t[i].kind != Token::Kind::Attr || r.t[i].key != "is") return r.bad(r.t[i], fmt::format("'pred' takes only is=, got '{}'", r.t[i].text));
    auto n = names(file, l, r.t[i]);
    if (!n) return std::unexpected(n.error());
    p.is = std::move(*n);
  }
  return p;
}

Result<Area> parse_area_word(std::string_view file, const Line& l) {
  LineReader r{file, l, {}, {}};
  if (auto ok = r.start(); !ok) return std::unexpected(ok.error());
  auto name = r.name();
  if (!name) return std::unexpected(name.error());
  if (r.t.size() > 1) return r.bad(r.t[1], fmt::format("'area' expects <name> \"what it means\", got '{}'", r.t[1].text));
  return Area{*name, r.desc, l.trivia, l.line};
}

Result<Rule> parse_rule(std::string_view file, const Line& l) {
  LineReader r{file, l, {}, {}};
  if (auto ok = r.start(); !ok) return std::unexpected(ok.error());
  Rule out;
  out.id = r.t[0].text;
  out.desc = r.desc;
  out.trivia = l.trivia;
  out.line = l.line;
  if (out.id.size() < 2 || out.id[0] != 'C' || !std::all_of(out.id.begin() + 1, out.id.end(), [](char c) { return c >= '0' && c <= '9'; })) {
    return r.bad(r.t[0], fmt::format("a rule is named C1, C2, ..., got '{}'", out.id));
  }
  std::size_t i = 1;
  for (; i < r.t.size() && r.t[i].kind == Token::Kind::Attr; ++i) {
    if (r.t[i].key != "on") return r.bad(r.t[i], fmt::format("'rule' takes only on=, got '{}'", r.t[i].text));
    for (const auto& k : base::split(r.t[i].value, ',')) {
      if (k != "add" && k != "change" && k != "repair") return r.bad(r.t[i], fmt::format("on= lists add, change, repair, got '{}'", k));
      out.on.push_back(k);
    }
  }
  // Claims: a predicate with brackets, then its conditions.
  std::vector<std::string> left, right;
  bool arrow = false;
  for (; i < r.t.size(); ++i) {
    const auto& x = r.t[i];
    if (x.kind != Token::Kind::Word) return r.bad(x, fmt::format("a claim is expected, got '{}'", x.text));
    if (x.text == "=>") {
      if (arrow) return r.bad(x, "a rule has one =>");
      arrow = true;
      continue;
    }
    auto& side = arrow ? right : left;
    if (x.text.starts_with('@') && !side.empty()) side.back() += " " + x.text;
    else side.push_back(x.text);
  }
  if (left.size() != 1 || right.empty()) return line_error(file, l, l.text_col, "rule expects <claim> => <claim>... \"why\"");
  auto claim = [&](const std::string& text) -> Result<Claim> {
    auto c = parse_claim(text);
    if (!c) return line_error(file, l, l.text_col, c.error().message);
    return c;
  };
  auto when = claim(left[0]);
  if (!when) return std::unexpected(when.error());
  out.when = std::move(*when);
  for (const auto& text : right) {
    auto c = claim(text);
    if (!c) return std::unexpected(c.error());
    out.expect.push_back(std::move(*c));
  }
  return out;
}

std::string meaning(const Word& w) {
  auto sorted = [](std::vector<std::string> v) {
    std::sort(v.begin(), v.end());
    return base::join(v, ",");
  };
  std::string out = w.condition ? "cond" : "type";
  if (!w.is.empty()) out += " is=" + sorted(w.is);
  if (!w.of.empty()) out += " of=" + sorted(w.of);
  return out;
}

std::string list(std::string_view key, const std::vector<std::string>& v) { return v.empty() ? std::string() : fmt::format(" {}={}", key, base::join(v, ",")); }

}  // namespace

std::string_view to_string(ArgRole r) { return r == ArgRole::In ? "in" : r == ArgRole::Out ? "out" : "inv"; }

std::string Predicate::signature() const {
  std::vector<std::string> r;
  for (auto x : roles) r.emplace_back(to_string(x));
  return name + "(" + base::join(r, ", ") + ")";
}

Result<Dictionary> parse_words(std::string_view text, std::string_view file) {
  auto recs = parse_records(text, file);
  if (!recs) return std::unexpected(recs.error());
  if (recs->size() != 1 || (*recs)[0].kind != "words") return kk::fail("S02", "expected one @words record", SourceLoc{std::string(file), 1, 1});
  const auto& rec = (*recs)[0];
  if (!rec.sections.empty()) return kk::fail("S07", "unexpected section in @words", SourceLoc{std::string(file), rec.sections[0].line, 1});
  Dictionary d;
  d.project = rec.id;
  d.header = rec.trivia;
  d.tail = rec.tail;
  d.file = std::string(file);
  auto put = [](auto&& r, auto& into) -> VoidResult {
    if (!r) return std::unexpected(r.error());
    into.push_back(std::move(*r));
    return {};
  };
  for (const auto& l : rec.lines) {
    VoidResult r;
    if (l.directive == "type" || l.directive == "cond") r = put(parse_word(file, l), d.words);
    else if (l.directive == "pred") r = put(parse_predicate(file, l), d.predicates);
    else if (l.directive == "area") r = put(parse_area_word(file, l), d.areas);
    else if (l.directive == "rule") r = put(parse_rule(file, l), d.rules);
    else r = line_error(file, l, l.col, fmt::format("unknown line '{}' in @words (type, cond, pred, area, rule)", l.directive));
    if (!r) return std::unexpected(r.error());
  }
  return d;
}

std::string write_words(const Dictionary& d) {
  std::string out;
  auto line = [&](const Trivia& trivia, const std::string& text) {
    if (trivia.gap) out += "\n";
    emit(out, trivia, text);
  };
  line(d.header, "@words " + d.project);
  for (bool condition : {false, true}) {
    for (const auto& w : d.words) {
      if (w.condition != condition) continue;
      line(w.trivia, format_line(condition ? "cond" : "type", w.name + list("is", w.is) + list("of", w.of) + list("not", w.excludes) + " " + base::quote(w.desc)));
    }
  }
  for (const auto& p : d.predicates) line(p.trivia, format_line("pred", p.signature() + list("is", p.is) + " " + base::quote(p.desc)));
  for (const auto& a : d.areas) line(a.trivia, format_line("area", a.name + " " + base::quote(a.desc)));
  for (const auto& r : d.rules) {
    std::string args = r.id + list("on", r.on) + " " + r.when.str() + " =>";
    for (const auto& c : r.expect) args += " " + c.str();
    line(r.trivia, format_line("rule", args + " " + base::quote(r.desc)));
  }
  for (const auto& c : d.tail) out += (c.empty() ? "#" : "# " + c) + "\n";
  return out;
}

std::vector<WordConflict> merge_words(Dictionary& into, const std::vector<Word>& more) {
  std::vector<WordConflict> out;
  for (const auto& w : more) {
    const auto it = std::ranges::find(into.words, w.name, &Word::name);
    if (it == into.words.end()) {
      into.words.push_back(w);
    } else if (meaning(*it) != meaning(w)) {
      out.push_back({w.name, meaning(*it), meaning(w)});
    }
  }
  return out;
}

}  // namespace kk::project
