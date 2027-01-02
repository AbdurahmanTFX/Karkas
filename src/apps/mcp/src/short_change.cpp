#include "short_change.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"

namespace kk::mcp {

namespace {

struct Card {
  std::string path;
  bool fresh = false, gone = false;
  std::vector<std::string> lines;  // each begins with '+', '-' or ' '

  [[nodiscard]] auto count(char op) const {
    return std::ranges::count_if(lines, [op](const std::string& l) { return l.starts_with(op); });
  }
  [[nodiscard]] std::string head() const {
    if (gone) return fmt::format("- {}  removed\n", path);
    if (fresh) return fmt::format("+ {}  new, {} lines\n", path, lines.size());
    return fmt::format("~ {}  +{} -{}\n", path, count('+'), count('-'));
  }
};

struct Answer {
  std::string before;  // the cards
  std::vector<Card> cards;
};

// With the blanks they begin with (base::split takes them away): one says that a line stays.
std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  while (!text.empty()) {
    const auto to = std::min(text.find('\n'), text.size());
    out.emplace_back(text.substr(0, to));
    text.remove_prefix(std::min(to + 1, text.size()));
  }
  return out;
}

// edit::preview_diff: "--- a/<path>" and "+++ b/<path>" before the lines of each card, /dev/null where there is none.
Answer parts_of(std::string_view answer) {
  constexpr std::string_view kNone = "/dev/null";
  Answer out;
  const auto lines = lines_of(answer);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (lines[i].starts_with("--- ") && i + 1 < lines.size() && lines[i + 1].starts_with("+++ ")) {
      const std::string was = lines[i].substr(4), is = lines[i + 1].substr(4);
      Card c;
      c.fresh = was == kNone;
      c.gone = is == kNone;
      c.path = (c.gone ? was : is).substr(c.fresh && c.gone ? 0 : 2);
      out.cards.push_back(std::move(c));
      ++i;
    } else if (out.cards.empty()) {
      out.before += lines[i] + "\n";
    } else {
      out.cards.back().lines.push_back(lines[i]);
    }
  }
  return out;
}

// A line of a card however it is laid out and quoted.
std::string bare(std::string_view line) {
  std::string out(line);
  std::erase_if(out, [](char c) { return c == ' ' || c == '\t' || c == '"' || c == '\\' || c == '\r'; });
  return out;
}

}  // namespace

std::string short_proposal(std::string_view answer, std::string_view diff) {
  const auto a = parts_of(answer);
  if (a.cards.empty()) return std::string(answer);
  std::set<std::string> said;
  for (const auto& l : base::split(diff, '\n')) said.insert(bare(l));
  std::string out = a.before, more;
  for (const auto& c : a.cards) {
    out += c.head();
    if (c.gone) continue;
    for (const auto& l : c.lines) {
      if (!l.starts_with(' ') && !l.starts_with("+@block ") && !said.contains(bare(l))) more += fmt::format("  {}: {}\n", c.path, l);
    }
  }
  if (!more.empty()) out += "Beside the lines of your diff:\n" + more;
  return out + "(kk_changes with its id shows the change in its cards)\n";
}

std::string short_change(std::string_view answer) {
  constexpr std::size_t kAround = 2;
  const auto a = parts_of(answer);
  if (a.cards.empty()) return std::string(answer);
  std::string out = a.before;
  for (const auto& c : a.cards) {
    out += c.head();
    if (c.fresh || c.gone) continue;
    std::vector<bool> shown(c.lines.size(), false);
    for (std::size_t i = 0; i < c.lines.size(); ++i) {
      if (c.lines[i].starts_with(' ')) continue;
      for (auto k = i < kAround ? 0 : i - kAround; k < std::min(c.lines.size(), i + kAround + 1); ++k) shown[k] = true;
    }
    for (std::size_t i = 0; i < c.lines.size(); ++i) {
      if (shown[i]) out += c.lines[i] + "\n";
      else if (i == 0 || shown[i - 1]) out += " ...\n";
    }
  }
  return out;
}

}  // namespace kk::mcp
