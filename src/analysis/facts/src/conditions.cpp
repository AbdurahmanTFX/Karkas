#include "conditions.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

#include "cpp_tokens.hpp"

namespace kk::analysis {

namespace {

constexpr std::size_t kMost = 24;  // settings of one condition: those behind are not tried

// The line with one blank between two words and none elsewhere.
std::string tight(std::string_view line) {
  std::string out;
  bool blank = false;
  for (const char c : without_comments(line)) {
    if (c == '\\' || std::isspace(static_cast<unsigned char>(c)) != 0) {
      blank = true;
      continue;
    }
    if (blank && !out.empty() && word_char(out.back()) && word_char(c)) out += ' ';
    out += c;
    blank = false;
  }
  return out;
}

// Where `sign` stands outside of every bracket and string.
std::size_t outside(std::string_view s, std::string_view sign) {
  int depth = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '"' || s[i] == '\'') {
      const auto end = s.find(s[i], i + 1);
      if (end == npos) return npos;
      i = end;
    } else if (s[i] == '(') {
      ++depth;
    } else if (s[i] == ')') {
      --depth;
    } else if (depth == 0 && s.substr(i).starts_with(sign)) {
      return i;
    }
  }
  return npos;
}

// "(...)" with nothing behind the bracket of the first.
bool in_brackets(std::string_view s) {
  if (!s.starts_with("(")) return false;
  int depth = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    depth += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
    if (depth == 0) return i + 1 == s.size();
  }
  return false;
}

bool is_word(std::string_view s) { return !s.empty() && std::ranges::all_of(s, word_char); }

void add(Settings& to, const Settings& more) {
  for (const auto& s : more) {
    if (to.size() < kMost && std::ranges::find(to, s) == to.end()) to.push_back(s);
  }
}

}  // namespace

std::string without_comments(std::string_view line) {
  std::string out;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const auto rest = line.substr(i);
    if (rest.starts_with("//")) break;
    if (rest.starts_with("/*")) {
      const auto end = line.find("*/", i + 2);
      if (end == npos) break;
      i = end + 1;
      out += ' ';
    } else {
      out += line[i];
    }
  }
  return out;
}

bool fits(const Setting& s, const Truth& t) {
  return std::ranges::all_of(s, [&](const auto& x) { return t[static_cast<std::size_t>(x.first)] != (x.second ? 0 : 1); });
}

bool is_so(const Setting& s, const Truth& t) {
  return std::ranges::all_of(s, [&](const auto& x) { return t[static_cast<std::size_t>(x.first)] == (x.second ? 1 : 0); });
}

void set(const Setting& s, Truth& t) {
  for (const auto& [name, is] : s) t[static_cast<std::size_t>(name)] = is ? 1 : 0;
}

Settings both(const Settings& a, const Settings& b) {
  Settings out;
  for (const auto& x : a) {
    for (const auto& y : b) {
      auto all = x;
      bool can = true;
      for (const auto& one : y) {
        const auto at = std::ranges::find(all, one.first, &std::pair<int, bool>::first);
        if (at == all.end()) all.push_back(one);
        else can = can && at->second == one.second;
      }
      std::ranges::sort(all);
      if (can) add(out, {all});
    }
  }
  return out;
}

Condition Conditions::read(std::string_view word, std::string_view rest) {
  auto out = of(tight(rest));
  if (word.ends_with("ndef")) std::swap(out.holds, out.fails);
  return out;
}

std::optional<int> Conditions::known(std::string_view name) const {
  const auto at = names_.find(name);
  return at == names_.end() ? std::nullopt : std::optional(at->second);
}

Condition Conditions::name(std::string_view text) {
  const auto at = names_.try_emplace(std::string(text), static_cast<int>(names_.size())).first->second;
  return {{{{at, true}}}, {{{at, false}}}};
}

Condition Conditions::of(std::string_view s) {
  if (outside(s, "?") != npos) return name(s);
  for (const std::string_view sign : {"||", "&&"}) {
    const auto at = outside(s, sign);
    if (at == npos) continue;
    auto a = of(s.substr(0, at)), b = of(s.substr(at + 2));
    const bool any = sign == "||";
    if (any) std::swap(a.holds, a.fails), std::swap(b.holds, b.fails);
    Condition out{both(a.holds, b.holds), std::move(a.fails)};
    add(out.fails, b.fails);
    if (any) std::swap(out.holds, out.fails);
    return out;
  }
  if (in_brackets(s)) return of(s.substr(1, s.size() - 2));
  if (s.starts_with("defined") && s.size() > 8 && !word_char(s[7])) {
    auto of_it = s.substr(7);
    while (in_brackets(of_it)) of_it = of_it.substr(1, of_it.size() - 2);
    if (of_it.starts_with(" ")) of_it.remove_prefix(1);
    if (is_word(of_it)) return name(of_it);
  }
  if (const auto rest = s.substr(std::min<std::size_t>(1, s.size())); s.starts_with("!") && !rest.starts_with("=")) {
    static const std::string_view kSigns[] = {"=", "<", ">", "+", "-", "*", "/", "%", "&", "|", "^"};
    const bool alone = std::ranges::none_of(kSigns, [&](std::string_view sign) { return outside(rest, sign) != npos; });
    if (alone) {
      auto out = of(rest);
      std::swap(out.holds, out.fails);
      return out;
    }
  }
  if (!s.empty() && std::isdigit(static_cast<unsigned char>(s.front())) != 0 && is_word(s)) {  // 0, 1, 201103L
    const bool zero = s.find_first_not_of("0xXuUlL") == npos;
    return zero ? Condition{{}, {{}}} : Condition{{{}}, {}};
  }
  return name(s);
}

}  // namespace kk::analysis
