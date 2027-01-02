#include "unfinished.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/validate.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

bool is_written(const project::Schema& schema, const std::vector<analysis::CodeFile>& files, const project::Block& b) {
  bool header = false;
  for (const auto& f : files) {
    if (f.block != b.id || f.skeleton) continue;
    if (f.role == "impl") return true;
    header = header || f.role == "api";
  }
  if (b.external()) {
    std::error_code ec;
    return header || std::ranges::any_of(b.file_list(), [&](const std::string& f) { return fs::exists(schema.root / f, ec); });
  }
  return header && (b.kind == project::BlockKind::Shared || analysis::whole_in_headers(schema, files, b.id));
}

}  // namespace

Result<Standing> standing(const fs::path& root, const fs::path& known) {
  auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  Standing out;
  out.schema = std::move(*schema);
  out.files = analysis::collect_code_files(out.schema);
  for (const auto& b : out.schema.blocks) {
    if (b.has_code() && is_written(out.schema, out.files, b)) out.written.insert(b.id);
  }
  const auto analyzer = guarantees::code_analyzer();
  if (auto idx = analysis::Index::open(root)) {
    std::error_code ec;
    if (!known.empty() && fs::exists(known, ec)) (void)(*idx)->take_facts(known);
    if ((*idx)->update({false, analyzer.get()})) {
      out.issues = (*idx)->issues();
      if (std::ranges::any_of(out.schema.blocks, [](const project::Block& b) { return b.external(); })) {
        out.imported_calls = analysis::imported_calls_missing(out.schema, (*idx)->cached_facts(out.files, analyzer.get()));
      }
      return out;
    }
  }
  out.issues = project::check_schema(out.schema);
  auto drift = guarantees::check_code(out.schema);
  std::ranges::move(drift, std::back_inserter(out.issues));
  return out;
}

std::vector<std::string> unwritten(const Standing& s) {
  std::vector<std::string> out;
  if (project::is_notes_project(s.schema.project)) return out;
  for (const auto& b : s.schema.blocks) {
    if (b.has_code() && b.box == project::Box::None && !s.written.contains(b.id)) out.push_back(b.id);  // a box may be empty: all of it was cut
  }
  return out;
}

bool moved_from(const Standing& before, const Standing& now, const std::string& block) {
  std::set<std::string> had;
  for (const auto& f : before.files) {
    if (!f.block.empty() && !f.skeleton) had.insert(f.path);
  }
  const auto of_code = [&](const analysis::CodeFile& f) { return f.block == block && (f.role == "impl" || f.role == "api"); };
  return std::ranges::any_of(now.files, of_code) && std::ranges::none_of(now.files, [&](const analysis::CodeFile& f) { return of_code(f) && !had.contains(f.path); });
}

std::vector<std::string> without_tests(const Standing& s) {
  std::vector<std::string> out;
  for (const auto& b : s.schema.blocks) {
    const bool gives = std::ranges::any_of(b.ports, [](const project::Port& p) { return p.dir == project::PortDir::Fn; });
    if (b.kind != project::BlockKind::Leaf || b.external() || !gives || !s.written.contains(b.id)) continue;
    if (std::ranges::none_of(s.files, [&](const analysis::CodeFile& f) { return f.block == b.id && f.role == "test"; })) out.push_back(b.id);
  }
  return out;
}

// Those whose tests ask in words checks_something knows; of a script nobody can say what it asks.
constexpr std::array<std::string_view, 10> kReadable = {"cpp", "python", "javascript", "typescript", "go", "rust", "java", "kotlin", "csharp", "ruby"};

std::vector<Found::Test> idle_tests(const Standing& s) {
  std::vector<Found::Test> out;
  for (const auto& f : s.files) {
    if (f.role != "test" || f.block.empty()) continue;
    const auto name = fs::path(f.path).stem().string();
    const bool is_test = base::contains(base::to_lower(name), "test") || base::contains(base::to_lower(name), "spec");  // no helper beside them
    const auto* lang = project::language_of(f.path);
    if (!is_test || lang == nullptr || !std::ranges::contains(kReadable, std::string_view(lang->id))) continue;
    if (const auto text = base::read_file(s.schema.root / f.path); text && !checks_something(*text)) out.push_back({f.block, f.path});
  }
  return out;
}

std::vector<std::string> blocks_of(const std::vector<std::string>& files, const Standing& now, const Standing& before) {
  std::set<std::string> out;
  std::map<std::string, std::string> owner;
  for (const auto* s : {&before, &now}) {
    for (const auto& f : s->files) owner[f.path] = f.block;
    for (const auto& b : s->schema.blocks) owner[b.dir + "/block.ksl"] = b.id;
  }
  for (const auto& f : files) {
    if (const auto it = owner.find(f); it != owner.end() && !it->second.empty()) out.insert(it->second);
  }
  return {out.begin(), out.end()};
}

std::string sources_print(const Standing& s) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& f : analysis::collect_code_files(s.schema)) items.emplace_back(f.path, f.hash);
  for (const auto& b : s.schema.blocks) {
    const auto card = b.dir + "/block.ksl";
    items.emplace_back(card, base::xxh3_hex(base::read_file(s.schema.root / card).value_or("")));
  }
  return base::combine_hashes(std::move(items));
}

}  // namespace kk::build
