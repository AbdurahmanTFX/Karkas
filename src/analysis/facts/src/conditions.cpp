#include "conditions.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>

#include "cpp_tokens.hpp"

namespace kk::analysis {

namespace {

constexpr std::size_t kMost = 24;  // settings of one condition: those behind are not tried
constexpr std::size_t kMostNames = 4096;  // in them all: of an #if with a thousand #elif each says what every one before it was not
constexpr std::size_t kLongest = 4096, kParts = 64, kDeepest = 32;  // what is longer, or deeper in brackets, counts as one name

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
      if (out.size() >= kMost || (!out.empty() && (out.size() + 1) * out.back().size() > kMostNames)) return out;
      Setting all;
      all.reserve(x.size() + y.size());
      std::ranges::set_union(x, y, std::back_inserter(all));
      if (std::ranges::adjacent_find(all, {}, &std::pair<int, bool>::first) == all.end()) add(out, {all});
    }
  }
  return out;
}

// A condition with its brackets looked up once. What stands in a bracket or a string is gone past in one step.
class Conditions::Line {
 public:
  using Part = std::pair<std::size_t, std::size_t>;
  explicit Line(std::string_view s) : s_(s), ends_(s.size(), npos) {
    std::vector<std::size_t> open;
    for (std::size_t i = 0; i < s.size(); ++i) {
      if (s[i] == '"' || s[i] == '\'') {
        const auto end = s.find(s[i], i + 1);
        ends_[i] = end == npos ? s.size() - 1 : end;
        i = ends_[i];
      } else if (s[i] == '(') {
        open.push_back(i);
      } else if (s[i] == ')' && !open.empty()) {
        ends_[open.back()] = i;
        open.pop_back();
      }
    }
  }
  // Where `sign` stands in this part, outside of every bracket and string.
  [[nodiscard]] std::size_t find(const Part& part, std::string_view sign) const {
    for (std::size_t i = part.first; i < part.second; ++i) {
      if (s_.substr(i, part.second - i).starts_with(sign)) return i;
      if (ends_[i] != npos) i = ends_[i];
    }
    return npos;
  }
  [[nodiscard]] bool in_brackets(const Part& part) const { return part.second > part.first + 1 && s_[part.first] == '(' && ends_[part.first] == part.second - 1; }
  [[nodiscard]] std::string_view text(const Part& part) const { return s_.substr(part.first, part.second - part.first); }

 private:
  std::string_view s_;
  std::vector<std::size_t> ends_;  // of the bracket or the string that begins here
};

Condition Conditions::read(std::string_view word, std::string_view rest) {
  const auto said = tight(rest);
  auto out = said.size() > kLongest ? name(said) : of(Line(said), {0, said.size()}, 0);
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

Condition Conditions::of(const Line& line, std::pair<std::size_t, std::size_t> part, std::size_t depth) {
  bool no = false;  // "!" before it, and before that
  const auto as_said = [&](Condition c) {
    if (no) std::swap(c.holds, c.fails);
    return c;
  };
  for (;;) {
    const auto s = line.text(part);
    if (depth > kDeepest || line.find(part, "?") != npos) return as_said(name(s));
    for (const std::string_view sign : {"||", "&&"}) {
      std::vector<Line::Part> parts;
      for (auto left = part;;) {
        const auto at = line.find(left, sign);
        parts.emplace_back(left.first, at == npos ? left.second : at);
        if (at == npos) break;
        left.first = at + 2;
      }
      if (parts.size() == 1) continue;
      if (parts.size() > kParts) return as_said(name(s));
      const bool any = sign == "||";
      Condition out{{{}}, {}};  // all of them
      for (const auto& p : parts) {
        auto c = of(line, p, depth + 1);
        if (any) std::swap(c.holds, c.fails);
        out.holds = both(out.holds, c.holds);
        add(out.fails, c.fails);
      }
      if (any) std::swap(out.holds, out.fails);
      return as_said(std::move(out));
    }
    if (line.in_brackets(part)) {
      ++part.first, --part.second;
      continue;
    }
    if (s.starts_with("!") && !s.starts_with("!=")) {
      static const std::string_view kSigns[] = {"=", "<", ">", "+", "-", "*", "/", "%", "&", "|", "^"};
      auto behind = part;
      while (behind.first < behind.second && line.text(behind).starts_with("!")) ++behind.first;
      if (std::ranges::none_of(kSigns, [&](std::string_view sign) { return line.find(behind, sign) != npos; })) {
        no = no != ((behind.first - part.first) % 2 == 1);
        part = behind;
        continue;
      }
    }
    if (s.starts_with("defined") && s.size() > 8 && !word_char(s[7])) {
      Line::Part of_it{part.first + 7, part.second};
      while (line.in_brackets(of_it)) ++of_it.first, --of_it.second;
      auto word = line.text(of_it);
      if (word.starts_with(" ")) word.remove_prefix(1);
      if (is_word(word)) return as_said(name(word));
    }
    if (!s.empty() && std::isdigit(static_cast<unsigned char>(s.front())) != 0 && is_word(s)) {  // 0, 1, 201103L
      const bool zero = s.find_first_not_of("0xXuUlL") == npos;
      return as_said(zero ? Condition{{}, {{}}} : Condition{{{}}, {}});
    }
    return as_said(name(s));
  }
}

}  // namespace kk::analysis
