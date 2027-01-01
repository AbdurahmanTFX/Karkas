#include "card_lines.hpp"

#include <algorithm>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"

namespace kk::edit {

namespace {

constexpr std::string_view kOfCpp = "# of C++: ";  // lines the person wrote for C++, while the project has none

std::vector<std::string> lines_of(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) out.push_back(line);
  return out;
}

// The lines of `text` after a change; its last one ends as it did.
std::string joined(const std::vector<std::string>& lines, const std::string& text) {
  auto out = base::join(lines, "\n");
  if (text.ends_with('\n') && !out.ends_with('\n')) out += '\n';
  return out;
}

std::string_view first_word(std::string_view line) {
  const auto t = base::trim(line);
  return t.substr(0, t.find_first_of(" \t"));
}

std::string comment_of(std::string_view line) {
  for (std::size_t i = 1; i < line.size(); ++i) {
    if (line[i] == '#' && (line[i - 1] == ' ' || line[i - 1] == '\t')) return std::string(base::trim(line.substr(i)));
  }
  return {};
}

}  // namespace

std::string with_line(const std::string& text, const std::string& key, const std::string& value) {
  const std::string end = base::contains(text, "\r\n") ? "\r" : "";
  std::vector<std::string> out;
  bool there = false;
  for (const auto& line : lines_of(text)) {
    if (first_word(line) != key) {
      out.push_back(line);
      continue;
    }
    const auto comment = comment_of(base::trim(line));
    if (!value.empty() && !std::exchange(there, true)) out.push_back(project::format_line(key, value) + (comment.empty() ? "" : "  " + comment) + end);
    else if (!comment.empty()) out.push_back(comment + end);
  }
  if (!there && !value.empty()) {
    auto at = std::ranges::find_if(out, [](const std::string& l) { return first_word(l) == "lang"; });
    if (at == out.end()) at = std::ranges::find_if(out, [](const std::string& l) { return first_word(l) == "@project"; });
    if (at != out.end()) ++at;
    out.insert(at, project::format_line(key, value) + end);
  }
  return joined(out, text);
}

std::string without_cpp(const std::string& text, const std::string& key, const std::string& usual) {
  auto lines = lines_of(text);
  std::erase_if(lines, [&](const std::string& l) { return base::split_ws(l) == std::vector<std::string>{key, usual}; });
  for (auto& l : lines) {
    if (first_word(l) == key) l = std::string(kOfCpp) + l;
  }
  return joined(lines, text);
}

std::string with_cpp(const std::string& text, const std::string& key, const std::string& usual, bool set) {
  auto lines = lines_of(text);
  for (auto& l : lines) {
    const auto at = l.find(kOfCpp);
    if (set || !base::trim(l).starts_with(kOfCpp) || first_word(l.substr(at + kOfCpp.size())) != key) continue;
    l = l.substr(at + kOfCpp.size());
    set = true;
  }
  const auto out = joined(lines, text);
  return set ? out : with_line(out, key, usual);
}

}  // namespace kk::edit
