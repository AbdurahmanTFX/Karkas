#include "kk/analysis/unused.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <fmt/format.h>
#include <set>
#include <string_view>

#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"

namespace kk::analysis {

namespace {

// "Pager.last", "pager::last", ".last" -> last
std::string last_part(std::string_view name) {
  const auto at = name.find_last_of(".:");
  return base::to_ident(name.substr(at == std::string_view::npos ? 0 : at + 1));
}

// All words of a line, or only those that are said of something: pager.last, pager::last, p->last, "last".
void add_words(std::string_view line, bool all, std::set<std::string>& names) {
  constexpr std::string_view kBefore = ".:>\"'`";
  std::string word;
  for (std::size_t i = 0; i <= line.size(); ++i) {
    const char c = i < line.size() ? line[i] : ' ';
    if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') {
      word += c;
    } else if (!word.empty()) {
      const auto start = i - word.size();
      if (all || (start > 0 && kBefore.contains(line[start - 1]))) names.insert(base::to_ident(word));
      word.clear();
    }
  }
}

bool is_example(const std::string& path) {
  const auto parts = base::split(path, '/');
  return std::ranges::any_of(parts, [](const std::string& p) { return p == "example" || p == "examples"; });
}

void add_names(const FileFacts* facts, const std::string& text, std::set<std::string>& names) {
  const auto lines = base::split(text, '\n', false);  // the empty ones count: the facts name lines by their number
  std::vector<bool> inside(lines.size() + 1, false);  // of a function or a type, whose names are known
  if (facts != nullptr) {
    for (const auto& r : facts->refs) {
      if (r.kind == "call") names.insert(last_part(r.target));
    }
    for (const auto& d : facts->defs) {
      for (const auto* of : {&d.calls, &d.uses}) {
        for (const auto& n : *of) names.insert(last_part(n));
      }
      for (int i = std::max(d.from, 1); i <= d.to && i <= std::ssize(lines); ++i) inside[static_cast<std::size_t>(i)] = true;
    }
  }
  for (std::size_t i = 0; i < lines.size(); ++i) {
    add_words(lines[i], !inside[i + 1], names);
  }
}

}  // namespace

std::vector<std::string> unused_functions(Index& idx, const project::Block& b) {
  std::vector<std::string> out;
  const auto* schema = idx.schema();
  if (schema == nullptr) return out;
  std::set<std::string> names;
  for (const auto& f : collect_code_files(*schema)) {
    if (f.block == b.id || f.foreign || f.role == "test" || f.role == "mock" || is_example(f.path)) continue;
    if (const auto text = base::read_file(idx.root() / f.path)) add_names(idx.facts_of(f.hash), *text, names);
  }
  for (const auto& p : b.ports) {
    if (p.dir == project::PortDir::Fn && !names.contains(last_part(p.name)) && !std::ranges::contains(out, p.name)) out.push_back(p.name);
  }
  return out;
}

std::string unused_line(const std::vector<std::string>& functions) {
  if (functions.empty()) return {};
  constexpr std::size_t kMost = 8;
  std::vector<std::string> names;
  for (std::size_t i = 0; i < std::min(functions.size(), kMost); ++i) names.push_back(functions[i] + "()");
  if (functions.size() > kMost) names.push_back(fmt::format("{} more", functions.size() - kMost));
  return "not used here: " + base::join(names, ", ");
}

}  // namespace kk::analysis
