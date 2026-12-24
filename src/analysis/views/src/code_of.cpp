// One function instead of a whole file (docs/adr/0088).
#include <fmt/format.h>

#include <algorithm>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/piece.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace {
constexpr std::size_t kMaxBytes = 16 * 1024;  // of all definitions of a name together

int rank(const CodeFile& f) { return f.role == "impl" ? 0 : f.role == "api" ? 1 : f.role == "other" ? 2 : 3; }
}  // namespace

Result<std::string> Views::code_of(std::string_view block, std::string_view name) {
  const auto* s = idx_.schema();
  if (s == nullptr) return kk::fail("query", "no schema");
  const bool whole = block.empty() || block == "root";
  if (!whole && s->find(block) == nullptr) return kk::fail("query", fmt::format("unknown block '{}'", block));
  std::vector<CodeFile> files;
  for (auto& f : collect_code_files(*s)) {
    if (!f.block.empty() && (whole || project::Schema::is_under(block, f.block))) files.push_back(std::move(f));
  }
  std::stable_sort(files.begin(), files.end(), [](const CodeFile& a, const CodeFile& b) { return rank(a) < rank(b); });
  std::string out;
  if (base::trim(name).empty()) {
    if (whole) return kk::fail("query", "name a block or a function");
    for (const auto& f : files) {
      if (rank(f) == 3) continue;
      std::vector<std::string> names;
      if (const auto* facts = idx_.facts_of(f.hash)) {
        for (const auto& x : facts->symbols) {
          if (x.kind == "var" || x.kind == "alias" || std::find(names.begin(), names.end(), x.name) != names.end()) continue;
          names.push_back(x.name);
        }
      }
      const bool more = names.size() > 60;
      const auto all = names.size();
      if (more) names.resize(60);
      out += fmt::format("{} ({} lines){}{}{}\n", f.path, f.lines, names.empty() ? "" : ": ", base::join(names, ", "),
                         more ? fmt::format(" +{}", all - 60) : "");
    }
    return out.empty() ? std::string("(no code)\n") : out;
  }
  std::vector<std::string> left;
  for (const auto& f : files) {
    auto text = base::read_file(idx_.root() / f.path);
    if (!text) continue;
    for (const auto& p : project::pieces_of(*text, f.path, base::trim(name))) {
      const auto at = fmt::format("{}:{}-{}", f.path, p.from, p.to);
      if (!out.empty() && out.size() + p.text.size() > kMaxBytes) {
        left.push_back(at);
      } else if (p.text.size() > kMaxBytes) {
        out += at + "\n" + base::truncate_utf8(p.text, kMaxBytes) + "\n... (cut: read the rest of these lines in the file)\n";
      } else {
        out += at + "\n" + p.text;
      }
    }
  }
  if (out.empty()) {
    return kk::fail("query", fmt::format("no definition of {} in the code of {} (without a name kk_code lists what a block defines; kk_locate "
                                         "finds the block)",
                                         name, whole ? "the project" : block));
  }
  if (!left.empty()) out += "also in " + base::join(left, ", ") + "\n";
  return out;
}

}  // namespace kk::analysis
