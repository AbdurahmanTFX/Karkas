#include "kk/gui/chat_view.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/markdown.hpp"
#include "kk/base/text.hpp"

namespace kk::gui {

namespace {

// The last line of a run of the assistant (agents::talk): "deepseek-chat · 3 steps · $0.0021".
std::optional<std::pair<std::string, std::string>> model_and_cost(const std::string& line) {
  static const std::regex spent(R"(^(.+) · [0-9]+ steps? · \$([0-9.]+)$)");
  std::smatch m;
  if (!std::regex_match(line, m, spent)) return std::nullopt;
  return std::pair{m[1].str(), m[2].str()};
}

}  // namespace

std::vector<ChatTurn> chat_turns(const std::vector<ChatEntry>& entries) {
  std::vector<ChatTurn> out;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto kind = entries[i].kind;
    if (kind == ChatEntry::Kind::User) {
      out.push_back({});
      out.back().user = i;
      continue;
    }
    if (out.empty()) out.push_back({});
    auto& turn = out.back();
    const bool said = kind == ChatEntry::Kind::Said;
    if (!said && kind != ChatEntry::Kind::Progress && kind != ChatEntry::Kind::Log) {
      turn.answers.push_back(i);
      continue;
    }
    if (kind == ChatEntry::Kind::Progress && model_and_cost(entries[i].text)) {
      turn.spent = i;
      continue;
    }
    if (turn.parts.empty() || turn.parts.back().said != ChatTurn::kNone) turn.parts.push_back({});
    if (said) {
      turn.parts.back().said = i;
    } else {
      turn.parts.back().steps.push_back(i);
    }
  }
  return out;
}

ChatLeft left_by(const std::vector<ChatEntry>& entries, const ChatTurn& turn) {
  static const std::regex about(R"(^(?:created )?(T-[0-9]{4,})(?::|$))");
  static const std::regex proposal(R"(^proposal (N-[0-9]{4,}):)");
  ChatLeft out;
  const auto add = [](std::vector<std::string>& to, const std::string& what) {
    if (!what.empty() && std::ranges::find(to, what) == to.end()) to.push_back(what);
  };
  for (const auto& part : turn.parts) {
    for (const auto i : part.steps) {
      const auto& e = entries[i];
      if (e.kind != ChatEntry::Kind::Progress) continue;
      if (std::smatch m; std::regex_search(e.text, m, about)) add(out.tickets, m[1].str());
      if (std::smatch m; std::regex_search(e.text, m, proposal)) add(out.proposals, m[1].str());
      if (base::contains(e.text, " needs human approval")) {
        for (const auto& id : changes_in(e.text)) add(out.changes, id);
      }
      if (e.text.starts_with("next: ")) {
        for (const auto& c : next_commands(e.text)) add(out.next, c);
      }
    }
  }
  if (turn.spent != ChatTurn::kNone) {
    const auto by = model_and_cost(entries[turn.spent].text);
    const bool priced = by->second.find_first_of("123456789") != std::string::npos;
    out.spent = by->first + (priced ? " · $" + by->second : "");
  }
  return out;
}

std::optional<std::pair<std::string, int>> project_file(const std::filesystem::path& root, const std::string& href) {
  namespace fs = std::filesystem;
  static const std::regex line(R"(^(.*?)(?:#L([0-9]{1,7})(?:-.*)?|:([0-9]{1,7})(?::[0-9]+)?)$)");
  if (base::md::is_url(href)) return std::nullopt;
  std::string name = href;
  int at = 0;
  if (std::smatch m; std::regex_match(href, m, line)) {
    name = m[1].str();
    at = std::atoi((m[2].matched ? m[2] : m[3]).str().c_str());
  }
  name = base::md::percent_decode(name.substr(0, name.find('#')));
  if (name.empty()) return std::nullopt;
  const auto file = (root / name).lexically_normal().lexically_relative(root.lexically_normal());
  if (file.empty() || *file.begin() == "..") return std::nullopt;
  return std::pair{file.generic_string(), at};
}

ChatAnswer read_answer(const std::string& text) {
  ChatAnswer a;
  const auto first = base::trim(std::string_view(text).substr(0, text.find('\n')));
  if (!first.starts_with("@ticket ")) return a;
  auto id = first.substr(8);
  a.ticket = std::string(id.substr(0, id.find(' ')));
  std::string section;
  for (const auto& raw : base::split(text, '\n')) {
    const auto line = base::trim(raw);
    if (line.starts_with("--- ")) {
      section = std::string(line.substr(4));
      continue;
    }
    if (line.empty() || line[0] == '@' || line[0] == '#') continue;
    const auto sp = line.find(' ');
    const std::string key(line.substr(0, sp));
    std::string value(sp == std::string_view::npos ? std::string_view() : base::trim(line.substr(sp)));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
    if (section.empty() && key == "status") a.status = value;
    if (section != "result" && !(section.empty() && key == "note")) continue;
    if (key == "cost") {
      if (auto at = value.find("usd="); at != std::string::npos) {
        const double usd = std::strtod(value.c_str() + at + 4, nullptr);
        char buf[32];
        std::snprintf(buf, sizeof buf, usd < 0.1 ? "$%.3f" : "$%.2f", usd);
        if (usd >= 0.0005) a.cost = buf;
      }
    } else if (key != "status" && key != "state" && !value.empty()) {
      a.lines.emplace_back(key, value);
    }
  }
  return a;
}

std::vector<std::string> next_commands(const std::string& text) {
  static const std::regex re(
      R"(karkas (approve (?:L0|api)|expand (?:--all|[a-z0-9_]+(?:\.[a-z0-9_]+)*)|implement [a-z0-9_]+(?:\.[a-z0-9_]+)*|ticket run T-[0-9]{4,})(?![\w<-])(?! --))");
  std::vector<std::string> out;
  for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end && out.size() < 3; ++it) {
    const std::string cmd = "/" + (*it)[1].str();
    if (std::find(out.begin(), out.end(), cmd) == out.end()) out.push_back(cmd);
  }
  return out;
}

}  // namespace kk::gui
