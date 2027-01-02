#include "rules.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"

namespace kk::analysis::rules {

namespace {

bool in_cpp(const CodeFile& f) {
  const auto* l = project::language_of(f.path);
  return l != nullptr && (l->id == "cpp" || l->id == "c");
}

std::string last_name(const std::string& name) {
  const auto at = name.rfind("::");
  return at == std::string::npos ? name : name.substr(at + 2);
}

std::vector<std::string> lines_of(const CodeMap& m, const CodeFile& f) {
  const auto text = base::read_file(m.schema.root / f.path);
  return text ? base::split(*text, '\n', false) : std::vector<std::string>{};
}

// The last names of the functions with a body, tests and mocks left out: `IUi::~IUi() = default;` of a source file is one too.
std::set<std::string> written_in(const CodeMap& m) {
  std::set<std::string> out;
  for (const auto& f : m.facts.files) {
    const auto x = f.role == "test" || f.role == "mock" || !in_cpp(f) ? m.facts.facts.end() : m.facts.facts.find(f.path);
    if (x == m.facts.facts.end()) continue;
    const bool ends_declared = f.role != "api" && std::ranges::any_of(x->second.defs, [](const DefFact& d) { return d.kind == "declaration"; });
    const auto lines = ends_declared ? lines_of(m, f) : std::vector<std::string>{};
    for (const auto& d : x->second.defs) {
      if (d.kind == "function" || (ends_declared && d.kind == "declaration" && open_part(lines, d) == Open::Nothing)) out.insert(last_name(d.name));
    }
  }
  return out;
}

}  // namespace

void bodies(CodeMap& m, CheckOutput& out) {
  std::set<std::string> coded;  // blocks somebody has written: one that is only designed has its headers first
  for (const auto& f : m.facts.files) {
    if (f.role == "impl" && !f.skeleton && in_cpp(f)) coded.insert(f.block);
  }
  if (coded.empty()) return;
  const auto written = written_in(m);
  for (const auto& f : m.facts.files) {
    const auto* b = f.role == "api" && !f.skeleton && in_cpp(f) && coded.contains(f.block) ? m.schema.find(f.block) : nullptr;
    // A file imported code brought along ("files") may be written by a library or a macro; the block's own api/ is Karkas's to ask about.
    const auto x = b == nullptr || (b->external() && !f.path.starts_with(b->dir + "/")) ? m.facts.facts.end() : m.facts.facts.find(f.path);
    if (x == m.facts.facts.end()) continue;
    std::vector<std::string> lines;
    std::set<std::string> said;
    for (const auto& d : x->second.defs) {
      if (d.kind != "declaration" || written.contains(last_name(d.name)) || !said.insert(d.name).second) continue;
      if (lines.empty()) lines = lines_of(m, f);
      if (open_part(lines, d) != Open::Body) continue;
      add(out, "D13", 'W', f.block, fmt::format("{} is declared in {}/ and written nowhere", d.name, m.schema.project.dirs.api), f.path, d.from);
    }
  }
}

}  // namespace kk::analysis::rules
