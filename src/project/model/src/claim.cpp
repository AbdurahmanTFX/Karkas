#include "kk/project/claim.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <utility>

#include "formula_lines.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"

namespace kk::project {

namespace {

constexpr std::size_t kPartLineWidth = 160;  // of the arguments: a longer list of functions goes on in a second line

bool space(char c) { return c == ' ' || c == '\t'; }

std::unexpected<Error> claim_error(std::string message, std::size_t at) {
  return kk::fail("S04", std::move(message), SourceLoc{"", 1, static_cast<int>(at) + 1});
}

void tidy(std::vector<std::string>& names) {
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
}

}  // namespace

std::string Claim::str() const {
  std::string out = pred + "(" + base::join(args, ", ") + ")";
  for (const auto& w : when) out += " @" + w;
  return out;
}

Result<Claim> parse_claim(std::string_view s) {
  Claim c;
  std::size_t i = 0;
  auto skip = [&] {
    while (i < s.size() && space(s[i])) ++i;
  };
  // A name: everything up to a character of the notation, so that a wrong one is shown whole.
  auto word = [&] {
    const auto start = i;
    while (i < s.size() && !space(s[i]) && std::string_view("(),@&").find(s[i]) == std::string_view::npos) ++i;
    return std::string(s.substr(start, i - start));
  };
  skip();
  const auto pred_at = i;
  c.pred = word();
  if (c.pred.empty()) return claim_error("a claim is <predicate>(<word>, ...) [@<condition>...]", pred_at);
  if (!base::is_ident(c.pred)) return claim_error(fmt::format("'{}' is no name of a predicate ([a-z][a-z0-9_]*)", c.pred), pred_at);
  skip();
  if (i >= s.size() || s[i] != '(') return claim_error(fmt::format("'{}' needs its words in brackets: a claim is {}(<word>, ...)", c.pred, c.pred), i);
  ++i;
  while (true) {
    skip();
    const auto at = i;
    auto arg = word();
    if (arg.empty()) return claim_error(fmt::format("a word is missing in {}(...)", c.pred), at);
    if (!base::is_ident(arg)) return claim_error(fmt::format("'{}' is no word ([a-z][a-z0-9_]*)", arg), at);
    c.args.push_back(std::move(arg));
    skip();
    if (i < s.size() && s[i] == ',') {
      ++i;
      continue;
    }
    if (i < s.size() && s[i] == ')') {
      ++i;
      break;
    }
    return claim_error(fmt::format("')' or ',' expected in {}(...)", c.pred), i);
  }
  skip();
  auto condition = [&]() -> VoidResult {
    const auto at = i;
    auto w = word();
    if (w.empty()) return claim_error("a condition is missing", at);
    if (!base::is_ident(w)) return claim_error(fmt::format("'{}' is no condition ([a-z][a-z0-9_]*)", w), at);
    c.when.push_back(std::move(w));
    return {};
  };
  if (s.substr(i).starts_with("when") && (i + 4 == s.size() || space(s[i + 4]))) {
    i += 4;
    while (true) {
      skip();
      if (auto r = condition(); !r) return std::unexpected(r.error());
      skip();
      if (i >= s.size() || s[i] != '&') break;
      ++i;
    }
  }
  while (i < s.size() && s[i] == '@') {
    ++i;
    if (auto r = condition(); !r) return std::unexpected(r.error());
    skip();
  }
  if (i < s.size()) return claim_error(fmt::format("unexpected '{}' after the claim: conditions are written @<condition>", s.substr(i)), i);
  tidy(c.when);
  return c;
}

std::string ClaimRef::str() const { return fmt::format("{}{}{}.{}{}", block, block.empty() ? "" : ":", part, letter, id); }

std::optional<ClaimRef> parse_claim_ref(std::string_view s) {
  ClaimRef r;
  if (const auto colon = s.find(':'); colon != std::string_view::npos) {
    r.block = std::string(s.substr(0, colon));
    if (!base::is_block_path(r.block)) return std::nullopt;
    s.remove_prefix(colon + 1);
  }
  const auto dot = s.find('.');
  if (dot == std::string_view::npos || dot + 2 > s.size()) return std::nullopt;
  r.part = std::string(s.substr(0, dot));
  r.letter = s[dot + 1];
  const auto digits = s.substr(dot + 2);
  if (!base::is_ident(r.part) || (r.letter != 'G' && r.letter != 'A') || digits.empty() || digits.size() > 6 || digits.front() == '0') return std::nullopt;
  const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), r.id);
  if (ec != std::errc() || end != digits.data() + digits.size()) return std::nullopt;
  return r;
}

std::string Give::ref() const { return fmt::format("{}.G{}", part, id); }
std::string Need::ref() const { return fmt::format("{}.A{}", part, id); }
std::string Proof::ref() const { return fmt::format("{}.G{}", part, id); }

// --- the lines of a card -----------------------------------------------------------------------------

namespace {

std::unexpected<Error> line_error(const Record& rec, const Line& l, int col, std::string message) {
  return kk::fail("S04", std::move(message), SourceLoc{rec.file, l.line, col});
}

bool is_hash(std::string_view s) {
  return s.size() >= 4 && s.size() <= 32 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

template <class T>
void place(T& x, const Line& l) {
  x.trivia = l.trivia;
  x.line = l.line;
  x.col = l.col;
}

// A name of the code (operator<, operator==, a path with spaces) as KSL reads it back.
std::string name_word(const std::string& s) {
  const bool plain = !s.empty() && s.find_first_of(" \t\"#=()<>[]\\,") == std::string::npos;
  return plain ? s : base::quote(s);
}

std::string names_attr(std::string_view key, const std::vector<std::string>& names) {
  if (names.empty()) return {};
  const auto value = base::join(names, ",");
  const bool plain = value.find_first_of(" \t\"#=()<>[]\\") == std::string::npos;
  return fmt::format(" {}={}", key, plain ? value : base::quote(value));
}

std::string text_attr(std::string_view key, const std::string& value) { return value.empty() ? std::string() : fmt::format(" {}={}", key, base::quote(value)); }

// The head of give, need and proof: "<part>.G<n>".
Result<ClaimRef> own_ref(const Record& rec, const Line& l, const std::vector<Token>& t, char letter) {
  const auto r = t.empty() || t[0].kind != Token::Kind::Word ? std::nullopt : parse_claim_ref(t[0].text);
  if (!r || !r->block.empty() || r->letter != letter) {
    return line_error(rec, l, t.empty() ? l.text_col : t[0].col,
                      fmt::format("'{}' starts with <part>.{}<n> ({}1, {}2, ...){}", l.directive, letter, letter, letter,
                                  t.empty() ? "" : fmt::format(", got '{}'", t[0].text)));
  }
  return *r;
}

// The claim of give and need: every word after the head up to the first key=value.
Result<Claim> own_claim(const Record& rec, const Line& l, const std::vector<Token>& t, std::size_t& next) {
  next = 1;
  while (next < t.size() && t[next].kind == Token::Kind::Word) ++next;
  const auto from = next > 1 ? static_cast<std::size_t>(t[1].col - l.text_col) : l.text.size();
  const auto to = next < t.size() ? static_cast<std::size_t>(t[next].col - l.text_col) : l.text.size();
  auto c = parse_claim(std::string_view(l.text).substr(from, to - from));
  if (!c) return line_error(rec, l, l.text_col + static_cast<int>(from) + std::max(0, c.error().loc.col - 1), c.error().message);
  return c;
}

VoidResult no_word(const Record& rec, const Line& l, const Token& a) {
  if (a.kind == Token::Kind::Attr) return {};
  return line_error(rec, l, a.col, fmt::format("unexpected '{}', expected key=value", a.text));
}

}  // namespace

Result<AreaDecl> parse_area(const Record& rec, const Line& l) {
  auto t = tokenize(l, rec.file);
  if (!t) return std::unexpected(t.error());
  AreaDecl a;
  place(a, l);
  for (const auto& x : *t) {
    if (x.kind != Token::Kind::Attr || (x.key != "defines" && x.key != "implements")) {
      return line_error(rec, l, x.col, fmt::format("area expects defines=<area>[,<area>] or implements=<area>[,<area>], got '{}'", x.text));
    }
    for (const auto& name : base::split(x.value, ',')) {
      if (!base::is_ident(name)) return line_error(rec, l, x.col, fmt::format("'{}' is no name of an area ([a-z][a-z0-9_]*)", name));
      (x.key == "defines" ? a.defines : a.implements).push_back(name);
    }
  }
  if (a.defines.empty() && a.implements.empty()) return line_error(rec, l, l.text_col, "area expects defines=<area> or implements=<area>");
  return a;
}

VoidResult parse_part(const Record& rec, const Line& l, std::vector<PartDecl>& parts) {
  auto t = tokenize(l, rec.file);
  if (!t) return std::unexpected(t.error());
  if (t->empty() || (*t)[0].kind != Token::Kind::Word || !base::is_ident((*t)[0].text)) {
    return line_error(rec, l, t->empty() ? l.text_col : (*t)[0].col, "part expects <name> [code=<hash>] <function or file>..., its name being [a-z][a-z0-9_]*");
  }
  PartDecl p;
  p.name = (*t)[0].text;
  place(p, l);
  for (std::size_t i = 1; i < t->size(); ++i) {
    const auto& x = (*t)[i];
    if (x.kind != Token::Kind::Attr) {
      p.units.push_back(x.text);
    } else if (x.key != "code" || !is_hash(x.value)) {
      return line_error(rec, l, x.col, fmt::format("part expects code=<hash> or names, got '{}' (a name with '=' is quoted)", x.text));
    } else {
      p.code = x.value;
    }
  }
  const auto same = std::find_if(parts.begin(), parts.end(), [&](const PartDecl& x) { return x.name == p.name; });
  if (same == parts.end()) {
    parts.push_back(std::move(p));
    return {};
  }
  if (!p.code.empty()) return line_error(rec, l, l.text_col, fmt::format("part '{}' is written twice: a second line of a part only goes on with its names", p.name));
  same->units.insert(same->units.end(), p.units.begin(), p.units.end());
  same->trivia.lead.insert(same->trivia.lead.end(), p.trivia.lead.begin(), p.trivia.lead.end());
  if (p.trivia.has_trailing) same->trivia.lead.push_back(p.trivia.trailing);
  return {};
}

Result<Give> parse_give(const Record& rec, const Line& l) {
  auto t = tokenize(l, rec.file);
  if (!t) return std::unexpected(t.error());
  auto ref = own_ref(rec, l, *t, 'G');
  if (!ref) return std::unexpected(ref.error());
  Give g;
  g.part = ref->part;
  g.id = ref->id;
  place(g, l);
  std::size_t i = 1;
  auto c = own_claim(rec, l, *t, i);
  if (!c) return std::unexpected(c.error());
  g.claim = std::move(*c);
  for (; i < t->size(); ++i) {
    const auto& a = (*t)[i];
    if (auto r = no_word(rec, l, a); !r) return std::unexpected(r.error());
    if (a.key == "kind") {
      if (a.value != "impl") return line_error(rec, l, a.col, fmt::format("kind= of a guarantee is only impl, got '{}'", a.value));
      g.inner = true;
    } else if (a.key == "src") {
      if (a.value != "code" && a.value != "requirement" && a.value != "test" && a.value != "human") {
        return line_error(rec, l, a.col, fmt::format("src= must be code|requirement|test|human, got '{}'", a.value));
      }
      g.trust = a.value;
    } else if (a.key == "ev") {
      g.evidence = base::split(a.value, ',');
    } else if (a.key == "at") {
      if (!is_hash(a.value)) return line_error(rec, l, a.col, fmt::format("at= is a hash, got '{}'", a.value));
      g.at = a.value;
    } else if (a.key == "rely") {
      g.rely = a.value;
    } else if (a.key == "doubt") {
      g.doubt = a.value;
    } else if (a.key == "kill") {
      double v = -1;
      const auto [end, ec] = std::from_chars(a.value.data(), a.value.data() + a.value.size(), v);
      if (ec != std::errc() || end != a.value.data() + a.value.size() || !(v >= 0 && v <= 1)) {
        return line_error(rec, l, a.col, fmt::format("kill= is a share from 0 to 1, got '{}'", a.value));
      }
      g.kill = v;
    } else {
      return line_error(rec, l, a.col, fmt::format("unknown attribute '{}' for 'give'", a.key));
    }
  }
  return g;
}

Result<Need> parse_need(const Record& rec, const Line& l) {
  auto t = tokenize(l, rec.file);
  if (!t) return std::unexpected(t.error());
  auto ref = own_ref(rec, l, *t, 'A');
  if (!ref) return std::unexpected(ref.error());
  Need n;
  n.part = ref->part;
  n.id = ref->id;
  place(n, l);
  std::size_t i = 1;
  auto c = own_claim(rec, l, *t, i);
  if (!c) return std::unexpected(c.error());
  n.claim = std::move(*c);
  for (; i < t->size(); ++i) {
    const auto& a = (*t)[i];
    if (auto r = no_word(rec, l, a); !r) return std::unexpected(r.error());
    if (a.key != "by") return line_error(rec, l, a.col, fmt::format("unknown attribute '{}' for 'need'", a.key));
    const auto by = parse_claim_ref(a.value);
    if (!(by && by->letter == 'G') && !base::is_block_path(a.value)) {
      return line_error(rec, l, a.col, fmt::format("by= is <part>.G<n>, <block>:<part>.G<n>, <block> or outside, got '{}'", a.value));
    }
    n.by = a.value;
  }
  return n;
}

Result<Proof> parse_proof(const Record& rec, const Line& l) {
  auto t = tokenize(l, rec.file);
  if (!t) return std::unexpected(t.error());
  auto ref = own_ref(rec, l, *t, 'G');
  if (!ref) return std::unexpected(ref.error());
  if (t->size() != 2 || (*t)[1].kind == Token::Kind::Attr || (*t)[1].text.empty()) {
    return line_error(rec, l, l.text_col, "proof expects <part>.G<n> \"<name of the test>\"");
  }
  Proof p;
  p.part = ref->part;
  p.id = ref->id;
  p.test = (*t)[1].text;
  place(p, l);
  return p;
}

void emit_area(std::string& out, const AreaDecl& a) {
  const auto args = names_attr("defines", a.defines) + names_attr("implements", a.implements);
  emit(out, a.trivia, format_line("area", base::trim(args)));
}

void emit_part(std::string& out, const PartDecl& p) {
  std::string args = p.name + (p.code.empty() ? "" : " code=" + p.code);
  bool first = true;
  auto flush = [&] {
    emit(out, first ? p.trivia : Trivia{}, format_line("part", args));
    first = false;
    args = p.name;
  };
  for (const auto& u : p.units) {
    const auto word = name_word(u);
    if (args.size() > p.name.size() && args.size() + 1 + word.size() > kPartLineWidth) flush();
    args += " " + word;
  }
  if (first || args.size() > p.name.size()) flush();
}

void emit_give(std::string& out, const Give& g) {
  std::string args = g.ref() + " " + g.claim.str();
  if (g.inner) args += " kind=impl";
  if (g.trust != "code") args += " src=" + g.trust;
  args += names_attr("ev", g.evidence);
  if (!g.at.empty()) args += " at=" + g.at;
  if (!g.rely.empty()) args += " " + (g.rely.find_first_of(" \t&|()\"#\\") == std::string::npos ? "rely=" + g.rely : "rely=" + base::quote(g.rely));
  args += text_attr("doubt", g.doubt);
  if (g.kill >= 0) args += fmt::format(" kill={:.2f}", g.kill);
  emit(out, g.trivia, format_line("give", args));
}

void emit_need(std::string& out, const Need& n) {
  emit(out, n.trivia, format_line("need", n.ref() + " " + n.claim.str() + (n.by.empty() ? "" : " by=" + n.by)));
}

void emit_proof(std::string& out, const Proof& p) { emit(out, p.trivia, format_line("proof", p.ref() + " " + base::quote(p.test))); }

bool tests_vouch(double own, double all) { return own >= kOwnEnough || (own > 0 && all >= kAllEnough); }

}  // namespace kk::project
