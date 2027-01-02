// One function instead of a whole file (docs/adr/0088).
#include <fmt/format.h>

#include <algorithm>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/folders.hpp"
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
  std::string folder(base::trim(name));
  while (folder.ends_with('/')) folder.pop_back();
  if (!folder.empty()) folder += "/";
  const auto* b = whole ? nullptr : s->find(block);
  const bool boxed = b != nullptr && b->box != project::Box::None;
  if (boxed && folder.empty()) {
    return folders_text(folders_of(idx_, b->id)) + fmt::format("kk_code({0}, <folder>) lists what is defined there, kk_code({0}, <function>) gives one\n", b->id);
  }
  const bool of_folder = boxed && std::ranges::any_of(files, [&](const CodeFile& f) { return f.path.starts_with(folder); });
  if (of_folder || folder.empty()) {
    if (whole) return kk::fail("query", "name a block or a function");
    std::size_t left_out = 0;
    for (const auto& f : files) {
      if (rank(f) == 3 || (of_folder && !f.path.starts_with(folder))) continue;
      if (of_folder && out.size() > kMaxBytes) {
        ++left_out;
        continue;
      }
      std::vector<std::string> names;
      if (const auto* facts = idx_.facts_of(f)) {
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
    if (left_out > 0) out += fmt::format("({} more files: name a folder inside)\n", left_out);
    return out.empty() ? std::string("(no code)\n") : out;
  }
  std::vector<std::string> left;
  const std::string last(folder.substr(0, folder.size() - 1).substr(std::string_view(folder).substr(0, folder.size() - 1).find_last_of(".:") + 1));
  for (const auto& f : files) {
    if (f.foreign) continue;
    // Of the hundreds of files of a box only those that define such a name are read again.
    if (const auto* facts = boxed ? idx_.facts_of(f) : nullptr; facts != nullptr) {
      const bool there = std::ranges::any_of(facts->defs, [&](const DefFact& d) { return d.name.ends_with(last) || std::ranges::contains(d.also, last); }) ||
                         std::ranges::any_of(facts->symbols, [&](const SymbolFact& x) { return x.name.ends_with(last); });
      if (!there) continue;
    }
    auto text = base::read_file(idx_.root() / f.path);
    if (!text) continue;
    auto pieces = project::pieces_of(*text, f.path, base::trim(name));
    // One whose head is not written as most are, int (*get_op(int which))(int): the list names it.
    if (const auto* facts = idx_.facts_of(f); facts != nullptr) {
      const bool none = pieces.empty();
      std::vector<std::string> lines;
      for (const auto& d : facts->defs) {
        if (d.name != base::trim(name) || d.from < 1 || d.to < d.from || (!none && d.kind == "declaration")) continue;
        if (std::ranges::any_of(pieces, [&](const project::Piece& p) { return p.from <= d.to && d.from <= p.to; })) continue;
        if (lines.empty()) lines = base::split(*text, '\n', false);
        if (std::cmp_greater(d.to, lines.size())) continue;
        project::Piece p;
        p.from = d.from;
        p.to = d.to;
        for (int k = d.from; k <= d.to; ++k) p.text += lines[static_cast<std::size_t>(k - 1)] + "\n";
        pieces.push_back(std::move(p));
      }
      std::ranges::stable_sort(pieces, {}, &project::Piece::from);
    }
    for (const auto& p : pieces) {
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
