#include "command_lines.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/toml_lines.hpp"

namespace kk::edit {

namespace {

using Lines = std::vector<project::TomlLine>;
using project::toml_lines;

constexpr std::string_view kOwn = "# own (", kCloses = "): ", kByCmake = ", cmake", kWaits = "  # until there is a ";

auto at(Lines& lines, std::size_t i) { return lines.begin() + static_cast<std::ptrdiff_t>(i); }

std::string end_of(const project::TomlLine& l) { return l.text.ends_with('\r') ? "\r" : ""; }

// Where the setting stands and how many lines it takes; {n, 0} = nowhere.
std::pair<std::size_t, std::size_t> place(const Lines& lines, const Command& c) {
  const auto it = std::ranges::find_if(lines, [&](const auto& l) { return !l.goes_on && l.section == c.section && l.key == c.key; });
  const auto i = static_cast<std::size_t>(it - lines.begin());
  std::size_t n = it == lines.end() ? 0 : 1;
  while (n > 0 && i + n < lines.size() && lines[i + n].goes_on) ++n;
  return {i, n};
}

struct OwnLine {
  std::size_t at = 0;
  Owner owner;
  std::string said;  // the setting itself
};

// The comments of one command, in the order of the file: the last one is the newest.
std::vector<OwnLine> own_lines(const Lines& lines, const Command& c) {
  std::vector<OwnLine> out;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto t = base::trim(lines[i].text);
    const auto closes = t.find(kCloses);
    if (lines[i].goes_on || lines[i].section != c.section || !t.starts_with(kOwn) || closes == std::string_view::npos) continue;
    OwnLine own{i, {std::string(t.substr(kOwn.size(), closes - kOwn.size()))}, std::string(t.substr(closes + kCloses.size()))};
    if (own.owner.lang.ends_with(kByCmake)) {
      own.owner.by_cmake = true;
      own.owner.lang.resize(own.owner.lang.size() - kByCmake.size());
    }
    if (const auto setting = toml_lines(own.said); !setting.empty() && setting.front().key == c.key) out.push_back(std::move(own));
  }
  return out;
}

}  // namespace

std::string kept(const std::string& text, const Command& c, const std::string& value, const Owner& owner) {
  auto lines = toml_lines(text);
  const auto [now, n] = place(lines, c);
  if (n == 0) return text;  // one of the settings of this computer
  const std::string said = n == 1 ? std::string(base::trim(lines[now].text)) : std::string(c.key) + " = " + base::quote(value);
  project::TomlLine line{std::string(kOwn) + owner.lang + std::string(owner.by_cmake ? kByCmake : "") + std::string(kCloses) + said + end_of(lines[now]), std::string(c.section)};
  auto older = own_lines(lines, c);
  for (auto it = older.rbegin(); it != older.rend(); ++it) {  // the same one is not there twice
    if (it->owner.lang == owner.lang && it->said == said) lines.erase(at(lines, it->at));
  }
  older = own_lines(lines, c);
  lines.insert(at(lines, older.empty() ? place(lines, c).first : older.back().at + 1), std::move(line));
  return project::toml_text(lines);
}

Back own_back(const std::string& text, std::string_view lang, const std::array<bool, 3>& stays) {
  auto lines = toml_lines(text);
  bool any = false, of_lang = false;
  for (const auto& c : kCommands) {
    for (const auto& own : own_lines(lines, c)) {
      any = true;
      of_lang = of_lang || own.owner.lang == lang;
    }
  }
  if (!any) return {text};
  Back out{{}, true};
  for (std::size_t k = 0; k < kCommands.size(); ++k) {
    const auto& c = kCommands[k];
    if (stays[k]) continue;
    if (const auto [now, n] = place(lines, c); n > 0) lines.erase(at(lines, now), at(lines, now + n));
    auto own = own_lines(lines, c);
    if (of_lang) std::erase_if(own, [&](const OwnLine& o) { return o.owner.lang != lang; });
    if (own.empty()) continue;
    out.by_cmake = out.by_cmake || own.back().owner.by_cmake;
    auto& line = lines[own.back().at];
    line = {own.back().said + end_of(line), line.section, std::string(c.key)};
  }
  out.text = project::toml_text(lines);
  return out;
}

std::string with_waits(const std::string& text, const Command& c, const std::string& file) {
  auto lines = toml_lines(text);
  const auto [now, n] = place(lines, c);
  if (n == 0) return text;
  auto& line = lines[now + n - 1].text;
  const auto end = end_of(lines[now + n - 1]);
  const auto note = line.find(kWaits);
  if (note == std::string::npos && file.empty()) return text;
  line = (note == std::string::npos ? line.substr(0, line.size() - end.size()) : line.substr(0, note)) + (file.empty() ? "" : std::string(kWaits) + file) + end;
  return project::toml_text(lines);
}

bool waits(const std::string& text, const Command& c) {
  const auto lines = toml_lines(text);
  const auto [now, n] = place(lines, c);
  return n > 0 && base::contains(lines[now + n - 1].text, kWaits);
}

bool awaits_build(const std::string& text) {
  return std::ranges::any_of(toml_lines(text), [](const auto& l) { return !l.goes_on && base::trim(l.text) == kAwaitsBuild; });
}

std::string with_awaits(const std::string& text, bool on) {
  if (awaits_build(text) == on) return text;
  auto lines = toml_lines(text);
  if (on) {
    const auto lang = place(lines, {"project", "lang"});
    if (lang.second == 0) return text;
    lines.insert(at(lines, lang.first + lang.second), {std::string(kAwaitsBuild) + end_of(lines[lang.first]), "project"});
  } else {
    std::erase_if(lines, [](const auto& l) { return !l.goes_on && base::trim(l.text) == kAwaitsBuild; });
  }
  return project::toml_text(lines);
}

}  // namespace kk::edit
