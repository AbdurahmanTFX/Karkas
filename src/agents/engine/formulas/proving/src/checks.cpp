#include "checks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/project/lang.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

struct Cite {
  std::string path;
  int from = 0, to = 0;
};

// "tests/a.cpp:12-14", "tests/a.cpp:12"; the lines alone when the test has one file.
std::optional<Cite> cite_of(std::string_view s, const std::vector<build::TestCode>& code) {
  s = base::trim(s);
  Cite c;
  const auto colon = s.rfind(':');
  if (colon != std::string_view::npos) {
    c.path = s.substr(0, colon);
    s.remove_prefix(colon + 1);
  } else if (std::ranges::all_of(code, [&](const build::TestCode& x) { return x.path == code.front().path; })) {
    c.path = code.front().path;
  }
  auto number = [&]() -> int {
    int n = 0;
    std::size_t i = 0;
    while (i < s.size() && i < 7 && std::isdigit(static_cast<unsigned char>(s[i])) != 0) n = n * 10 + (s[i++] - '0');
    s.remove_prefix(i);
    return n;
  };
  c.from = c.to = number();
  if (s.starts_with('-')) {
    s.remove_prefix(1);
    c.to = number();
  }
  if (c.path.empty() || c.from <= 0 || c.to < c.from || !s.empty()) return std::nullopt;
  return c;
}

// The cited lines without their numbers; none when they are not of what was shown.
std::optional<std::string> lines_at(const Cite& c, const std::vector<build::TestCode>& code) {
  for (const auto& x : code) {
    if (x.path != c.path || c.from < x.from || c.to > x.to) continue;
    std::string out;
    std::string_view rest = x.text;
    for (int n = x.from; n <= c.to; ++n) {
      const auto end = std::min(rest.find('\n'), rest.size());
      if (n >= c.from) out += std::string(rest.substr(rest.find(' ') + 1, end - rest.find(' ') - 1)) + "\n";
      rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return out;
  }
  return std::nullopt;
}

}  // namespace

Tool links_tool() {
  const json schema = {{"type", "object"},
                       {"properties",
                        {{"links",
                          {{"type", "array"},
                           {"description", "empty when the test checks none of them"},
                           {"items",
                            {{"type", "object"},
                             {"properties",
                              {{"claim", {{"type", "string"}, {"description", "the guarantee, as it is named above its text: lib.ring:put.G1"}}},
                               {"asserts", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "the lines that check it: tests/ring_test.cpp:13-14"}}}}},
                             {"required", {"claim", "asserts"}}}}}}}},
                       {"required", {"links"}}};
  return {"links", "Finish: which guarantees this test checks.", schema.dump()};
}

bool decides(const std::string& path, std::string_view code) {
  static constexpr std::array kWords = {"assert", "expect", "check", "require", "verify", "should", "equal", "compare", "fail", "error", "abort", "throw", "raise", "panic", "exit", "diff", "cmp", "grep"};
  const auto* lang = project::language_of(path);
  const auto text = base::to_lower(lang != nullptr ? analysis::mask_code(*lang, code, true) : std::string(code));
  bool returns = false, script = false;
  std::string word;
  for (std::size_t i = 0; i <= text.size(); ++i) {
    if (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) != 0 || text[i] == '_')) {
      word += text[i];
      continue;
    }
    if (std::ranges::any_of(kWords, [&](const char* w) { return base::contains(word, w); })) return true;
    returns = returns || word == "return";
    script = script || (word == "test" && lang == nullptr);
    word.clear();
  }
  if (returns) return std::ranges::any_of(std::array{"==", "!=", "<", ">", "?", "1"}, [&](const char* s) { return base::contains(text, s); });
  return lang == nullptr && (script || base::contains(text, "[ "));
}

std::string links_of(const json& answer, const std::vector<std::string>& claims, const build::TestFacts& test, const std::vector<build::TestCode>& code, std::vector<Link>& links) {
  links.clear();
  if (!answer.contains("links") || !answer["links"].is_array()) return "- links must be a list";
  std::string wrong;
  for (const auto& x : answer["links"]) {
    Link l;
    l.claim = base::json_text(x, "claim");
    if (std::ranges::find(claims, l.claim) == claims.end()) wrong += fmt::format("- '{}' is none of the guarantees above\n", l.claim);
    const auto cites = x.is_object() ? x.value("asserts", json::array()) : json::array();
    if (!cites.is_array() || cites.empty()) wrong += fmt::format("- {}: name the lines that check it\n", l.claim);
    for (const auto& s : cites.is_array() ? cites : json::array()) {
      const auto said = s.is_string() ? s.get<std::string>() : s.dump();
      const auto c = cite_of(said, code);
      const auto text = c ? lines_at(*c, code) : std::nullopt;
      const auto file = std::ranges::find(test.files, c ? c->path : std::string(), &build::TestFile::path);
      if (!text) wrong += fmt::format("- {}: '{}' are no lines of the test\n", l.claim, said);
      else if (!file->lines.empty() && std::ranges::none_of(file->lines, [&](int n) { return n >= c->from && n <= c->to; })) wrong += fmt::format("- {}: {} did not run\n", l.claim, said);
      else if (!decides(c->path, *text)) wrong += fmt::format("- {}: {} checks nothing\n", l.claim, said);
      else l.asserts.push_back(c->from == c->to ? fmt::format("{}:{}", c->path, c->from) : fmt::format("{}:{}-{}", c->path, c->from, c->to));
    }
    links.push_back(std::move(l));
  }
  return std::string(base::trim(wrong));
}

}  // namespace kk::agents
