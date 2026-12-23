#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/talk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/text.hpp"
#include "kk/project/conversation.hpp"

namespace kk::agents {

namespace {

constexpr std::size_t kNote = 2'000;  // of what a command printed: its end says how it ended

// A long text without its middle, cut between two letters.
std::string shortened(std::string_view s, std::size_t most) {
  if (s.size() <= most) return std::string(s);
  constexpr std::string_view kGap = "\n... (cut here) ...\n";
  const std::size_t half = most / 2;
  auto from = s.size() - half;
  while (from < s.size() && (static_cast<unsigned char>(s[from]) & 0xC0U) == 0x80U) ++from;
  return base::truncate_utf8(s, half).append(kGap).append(s.substr(from));
}

std::string note(const std::string& text) { return "[Karkas: " + shortened(text, kNote) + "]"; }

// What a line of the record says to the model, an empty text when nothing.
Said turn_of(const project::ConversationLine& l, std::size_t most) {
  using Kind = project::ConversationLine::Kind;
  const std::string text(base::trim(l.text));
  if (text.empty()) return {};
  switch (l.kind) {
    case Kind::User: {
      const bool past = l.mode == "task" || l.mode == "bug";  // "/task ...", "/tester ..."
      return {true, (past ? "(given to the agents, not to you) " : "") + (l.scope.empty() ? "" : "(about " + l.scope + ") ") + shortened(text, most)};
    }
    case Kind::Said: return {false, shortened(text, most)};
    case Kind::Result:
      if (l.mode == "talk" || l.mode == "notes") return {false, shortened(text, most)};
      return {true, note(text)};
    case Kind::Error: return {true, note("error: " + text)};
    case Kind::Info: return {true, note(text)};
    case Kind::Progress: return {true, text.starts_with("created T-") || text.starts_with("proposal N-") ? note(text) : std::string()};
    case Kind::Log: break;
  }
  return {};
}

}  // namespace

std::vector<Said> history_of(const std::vector<project::ConversationLine>& lines, std::size_t chapter) {
  std::vector<Said> out;
  std::size_t last = 0;     // where the last whole chapter begins
  std::size_t current = 0;  // and the one that is being written
  std::size_t written = 0;  // its bytes so far
  for (const auto& l : lines) {
    auto turn = turn_of(l, chapter / 2);
    if (turn.text.empty()) continue;
    if (written >= chapter && l.kind == project::ConversationLine::Kind::User) {
      last = current;
      current = out.size();
      written = 0;
    }
    written += turn.text.size();
    out.push_back(std::move(turn));
  }
  out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(last));
  return out;
}

}  // namespace kk::agents
