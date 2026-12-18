// One function instead of a whole file (docs/adr/0088).
#include <fmt/format.h>

#include <algorithm>

#include "kk/core/lang.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/piece.hpp"
#include "kk/core/text.hpp"
#include "kk/index/index.hpp"

namespace kk::index {

namespace {
constexpr std::size_t kMaxBytes = 16 * 1024;  // of all definitions of a name together

int rank(const CodeFile& f) { return f.role == "impl" ? 0 : f.role == "api" ? 1 : f.role == "other" ? 2 : 3; }
}  // namespace

kk::Result<std::string> Index::code_of(std::string_view block, std::string_view name) {
  const auto* s = schema();
  if (s == nullptr) return kk::fail("query", "no schema");
  const bool whole = block.empty() || block == "root";
  if (!whole && s->find(block) == nullptr) return kk::fail("query", fmt::format("unknown block '{}'", block));
  std::vector<CodeFile> files;
  for (auto& f : collect_code_files(*s)) {
    if (!f.block.empty() && (whole || core::Schema::is_under(block, f.block))) files.push_back(std::move(f));
  }
  std::stable_sort(files.begin(), files.end(), [](const CodeFile& a, const CodeFile& b) { return rank(a) < rank(b); });
  std::string out;
  if (core::trim(name).empty()) {
    if (whole) return kk::fail("query", "name a block or a function");
    load_facts_cache();
    for (const auto& f : files) {
      if (rank(f) == 3) continue;
      std::vector<std::string> names;
      const auto it = facts_cache_.lower_bound(f.hash + "@");
      if (it != facts_cache_.end() && it->first.starts_with(f.hash + "@")) {
        for (const auto& x : it->second.symbols) {
          if (x.kind == "var" || x.kind == "alias" || std::find(names.begin(), names.end(), x.name) != names.end()) continue;
          names.push_back(x.name);
        }
      }
      const bool more = names.size() > 60;
      const auto all = names.size();
      if (more) names.resize(60);
      out += fmt::format("{} ({} lines){}{}{}\n", f.path, f.lines, names.empty() ? "" : ": ", core::join(names, ", "),
                         more ? fmt::format(" +{}", all - 60) : "");
    }
    return out.empty() ? std::string("(no code)\n") : out;
  }
  std::vector<std::string> left;
  for (const auto& f : files) {
    auto text = core::read_file(root_ / f.path);
    if (!text) continue;
    for (const auto& p : core::pieces_of(*text, f.path, core::trim(name))) {
      const auto at = fmt::format("{}:{}-{}", f.path, p.from, p.to);
      if (!out.empty() && out.size() + p.text.size() > kMaxBytes) {
        left.push_back(at);
      } else if (p.text.size() > kMaxBytes) {
        out += at + "\n" + core::truncate_utf8(p.text, kMaxBytes) + "\n... (cut: read the rest of these lines in the file)\n";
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
  if (!left.empty()) out += "also in " + core::join(left, ", ") + "\n";
  return out;
}

}  // namespace kk::index
