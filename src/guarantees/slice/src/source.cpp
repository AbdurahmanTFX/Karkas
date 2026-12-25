#include "source.hpp"

#include <fmt/format.h>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/lang.hpp"

namespace kk::guarantees {

using analysis::CodeSpan;
using analysis::Unit;

namespace {

constexpr std::size_t kSignature = 200;
constexpr std::size_t kComment = 160;
constexpr int kSignatureLines = 16;

std::string_view lang_of(const std::string& path) {
  const auto* l = project::language_of(path);
  return l == nullptr ? std::string_view() : std::string_view(l->id);
}

bool hash_comments(std::string_view lang) { return lang != "cpp" && lang != "javascript" && lang != "typescript" && lang != "java" && lang != "go" && lang != "rust" && lang != "csharp" && lang != "swift" && lang != "kotlin"; }

bool is_comment(std::string_view line, std::string_view lang) {
  const auto t = base::trim(line);
  return t.starts_with("//") || t.starts_with("/*") || t.starts_with("*") || t.ends_with("*/") || t.starts_with("--") || (hash_comments(lang) && t.starts_with("#"));
}

// "// Reads one frame." → "Reads one frame."
std::string_view without_marks(std::string_view line) {
  auto t = base::trim(line);
  while (!t.empty() && (t.front() == '/' || t.front() == '*' || t.front() == '#' || t.front() == '!' || t.front() == '-' || t.front() == '"' || t.front() == '\'')) t.remove_prefix(1);
  while (t.ends_with("*/") || t.ends_with("\"\"\"") || t.ends_with("'''")) t.remove_suffix(t.ends_with("*/") ? 2 : 3);
  return base::trim(t);
}

bool says_something(std::string_view line) {
  if (base::split_ws(line).size() < 4) return false;
  const auto low = base::to_lower(line);
  return !base::contains(low, "copyright") && !base::contains(low, "license") && !base::contains(low, "licence") && !base::contains(low, "spdx");
}

// The head of a definition: up to its body, its end or its list of initializers, on one line.
std::string head(std::string_view text, std::string_view lang) {
  std::string out;
  int depth = 0;
  bool closed = false;  // the list of parameters is behind us
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    const char next = i + 1 < text.size() ? text[i + 1] : '\0';
    if (c == '/' && next == '/') {
      i = std::min(text.find('\n', i), text.size()) - 1;
      continue;
    }
    if (c == '(' || c == '[') ++depth;
    if (c == ')' || c == ']') {
      --depth;
      closed = closed || (c == ')' && depth == 0);
    }
    if (depth == 0) {
      if (c == '{' || c == ';' || (c == '=' && next == '>')) break;
      if (c == ':' && next == ':') {
        out += "::";
        ++i;
        continue;
      }
      if (c == ':' && (lang == "python" || (lang == "cpp" && closed))) break;
    }
    if (std::isspace(static_cast<unsigned char>(c)) != 0) {
      if (!out.empty() && out.back() != ' ' && out.back() != '(') out += ' ';
    } else {
      out += c;
    }
  }
  for (const char* attribute : {"[[nodiscard]] ", "[[maybe_unused]] "}) out = base::replace_all(out, attribute, "");
  return base::truncate_utf8(base::trim(out), kSignature);
}

}  // namespace

const std::vector<std::string>& Source::lines(const std::string& path) {
  const auto it = files_.find(path);
  if (it != files_.end()) return it->second;
  const auto text = base::read_file(a_.schema->root / path).value_or("");
  std::vector<std::string> lines;  // as they are: base::split trims them
  for (std::size_t at = 0; at < text.size();) {
    const auto end = std::min(text.find('\n', at), text.size());
    lines.push_back(text.substr(at, end - at));
    if (lines.back().ends_with('\r')) lines.back().pop_back();
    at = end + 1;
  }
  return files_.emplace(path, std::move(lines)).first->second;
}

int Source::comment_above(const std::string& path, int from) {
  const auto& text = lines(path);
  const auto lang = lang_of(path);
  int first = from;
  while (first > 1 && static_cast<std::size_t>(first - 1) <= text.size()) {
    const auto line = base::trim(text[static_cast<std::size_t>(first - 2)]);
    if (line.empty() || !is_comment(line, lang)) break;
    --first;
    if (line.ends_with("*/") && !base::contains(line, "/*")) {  // up to where it opens
      while (first > 1 && !base::contains(text[static_cast<std::size_t>(first - 1)], "/*")) --first;
    }
  }
  return first;
}

std::string Source::code(const std::vector<std::size_t>& units) {
  const std::set<std::size_t> wanted(units.begin(), units.end());
  std::set<std::string> paths;
  for (const auto u : units) {
    const auto& at = a_.graph->units[u].at;
    const bool body = std::ranges::any_of(at, [](const CodeSpan& s) { return !s.prototype; });
    for (const auto& s : at) {
      if (!s.prototype || !body) paths.insert(s.path);
    }
  }
  std::string out;
  for (const auto& path : paths) {
    const auto& text = lines(path);
    // Whose is each line: a method written in a class is the method's, not the class's.
    struct Piece {
      int from, to;
      std::size_t unit;
    };
    std::vector<Piece> pieces;
    const auto& first = a_.graph->units[units.front()];
    const auto [begin, end] = a_.graph->of(first.block);
    std::size_t rest = end;
    for (auto u = begin; u < end; ++u) {
      const auto& unit = a_.graph->units[u];
      const bool body = std::ranges::any_of(unit.at, [](const CodeSpan& s) { return !s.prototype; });
      for (const auto& s : unit.at) {
        if (s.path != path || (s.prototype && body)) continue;
        if (unit.kind == "file") rest = u;
        else pieces.push_back({comment_above(path, s.from), s.to, u});
      }
    }
    std::ranges::stable_sort(pieces, std::ranges::greater{}, [](const Piece& p) { return p.to - p.from; });
    std::vector<std::size_t> owner(text.size() + 2, end);
    for (const auto& p : pieces) {
      for (int l = p.from; l <= p.to && static_cast<std::size_t>(l) <= text.size(); ++l) owner[static_cast<std::size_t>(l)] = p.unit;
    }
    const auto lang = lang_of(path);
    auto shown = [&](std::size_t l) {
      if (owner[l] != end) return wanted.contains(owner[l]);
      const auto line = base::trim(text[l - 1]);  // what is left of the file, without its includes and comments
      return rest != end && wanted.contains(rest) && !line.empty() && !line.starts_with("#include") && !line.starts_with("#pragma once") && !is_comment(line, lang);
    };
    for (std::size_t l = 1; l <= text.size(); ++l) {
      if (!shown(l)) continue;
      auto last = l;
      for (auto k = l + 1; k <= text.size(); ++k) {
        if (shown(k)) last = k;
        else if (!base::trim(text[k - 1]).empty() || owner[k] != end) break;
      }
      out += fmt::format("{}:{}-{}\n", path, l, last);
      for (auto k = l; k <= last; ++k) out += text[k - 1] + "\n";
      l = last;
    }
  }
  return out;
}

std::string Source::signature(std::size_t unit) {
  const auto& u = a_.graph->units[unit];
  if (u.at.empty()) return u.name;
  const auto declared = std::ranges::find_if(u.at, [](const CodeSpan& s) { return s.prototype; });
  const auto& s = u.kind == "function" && declared != u.at.end() ? *declared : u.at.front();
  const auto& text = lines(s.path);
  std::string all;
  for (int l = s.from; l <= std::min(s.to, s.from + kSignatureLines) && static_cast<std::size_t>(l) <= text.size(); ++l) all += text[static_cast<std::size_t>(l - 1)] + "\n";
  if (u.kind == "file") return "the rest of " + s.path;
  if (u.kind == "macro" || u.kind == "data") {
    const auto line = base::trim(std::string_view(all).substr(0, all.find('\n')));
    return base::truncate_utf8(line.ends_with(';') ? line.substr(0, line.size() - 1) : line, kSignature);
  }
  auto h = head(all, lang_of(s.path));
  if (h.empty()) return u.name;
  // A method says whose it is: "int Ring::pop(int n)".
  if (const auto owner = u.owner(); !owner.empty() && !base::contains(h, std::string(u.plain()))) {
    const auto sep = u.plain().substr(owner.size(), u.plain().size() > owner.size() + 2 && u.plain()[owner.size()] == ':' ? 2 : 1);
    const auto name = std::string(u.plain().substr(owner.size() + sep.size()));
    auto at = h.find(name + "(");
    while (at != std::string::npos && at > 0 && (std::isalnum(static_cast<unsigned char>(h[at - 1])) != 0 || h[at - 1] == '_')) at = h.find(name + "(", at + 1);
    if (at != std::string::npos) h.insert(at, std::string(owner) + std::string(sep));
  }
  return h;
}

std::string Source::words_of_comment(const std::string& path, const CodeSpan& at) {
  const auto& text = lines(path);
  for (int l = comment_above(path, at.from); l < at.from && static_cast<std::size_t>(l) <= text.size(); ++l) {
    const auto line = without_marks(text[static_cast<std::size_t>(l - 1)]);
    if (says_something(line)) return base::truncate_utf8(line, kComment);
  }
  if (lang_of(path) == "python") {  // the text under the head
    for (int l = at.from; l < at.to && static_cast<std::size_t>(l) < text.size(); ++l) {
      const auto line = base::trim(text[static_cast<std::size_t>(l)]);
      if (!line.starts_with("\"\"\"") && !line.starts_with("'''")) {
        if (base::trim(text[static_cast<std::size_t>(l - 1)]).ends_with(':')) break;
        continue;
      }
      return says_something(without_marks(line)) ? base::truncate_utf8(without_marks(line), kComment) : std::string();
    }
  }
  return {};
}

std::string Source::comment(std::size_t unit) {
  const auto& u = a_.graph->units[unit];
  for (const bool prototype : {true, false}) {
    for (const auto& s : u.at) {
      if (s.prototype != prototype) continue;
      if (auto c = words_of_comment(s.path, s); !c.empty()) return c;
    }
  }
  return {};
}

std::string code_of(const Assembly& a, const std::vector<std::size_t>& units) { return units.empty() ? std::string() : Source(a).code(units); }
std::string signature_of(const Assembly& a, std::size_t unit) { return Source(a).signature(unit); }
std::string comment_of(const Assembly& a, std::size_t unit) { return Source(a).comment(unit); }

}  // namespace kk::guarantees
