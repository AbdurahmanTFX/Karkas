#include "kk/gui/chat_view.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <regex>

#include "kk/base/text.hpp"

namespace kk::gui {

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
    const bool step = kind == ChatEntry::Kind::Progress || kind == ChatEntry::Kind::Log;
    (step ? out.back().steps : out.back().answers).push_back(i);
  }
  return out;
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
