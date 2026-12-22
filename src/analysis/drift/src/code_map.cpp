#include "code_map.hpp"

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/base/text.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

CodeMap::CodeMap(const project::Schema& of, const IndexFacts& with)
    : schema(of), facts(with), links(of.links()), path_index_([&] {
        std::vector<std::string> paths;
        for (const auto& f : with.files) paths.push_back(f.path);
        std::sort(paths.begin(), paths.end());
        return paths;
      }()) {
  for (const auto& f : facts.files) {
    known.insert(f.path);
    by_path_[f.path] = &f;
    const auto* ob = f.block.empty() ? nullptr : schema.find(f.block);
    if (ob != nullptr && ob->external()) external_by_name_[fs::path(f.path).filename().string()].push_back(&f);
  }
  for (const auto& b : schema.blocks) {
    auto a = project::allowed_api_blocks(schema, b.id, links);
    allowed[b.id] = {a.begin(), a.end()};
  }
  read_roots();
  read_symbols();
}

const CodeFile* CodeMap::file(const std::string& path) const {
  auto it = by_path_.find(path);
  return it == by_path_.end() ? nullptr : it->second;
}

// Only the roots that hold files are tried: an imported project's blocks have none, and trying
// 2 × 318 roots for every include took seconds (ADR 0028).
void CodeMap::read_roots() {
  const auto& dirs = schema.project.dirs;
  auto holds_files = [&](const std::string& root) {
    auto it = known.lower_bound(root + "/");
    return it != known.end() && it->starts_with(root + "/");
  };
  for (const auto& b : schema.blocks) {
    if (!b.has_code()) continue;
    if (auto root = b.dir + "/" + dirs.api; holds_files(root)) api_roots_.emplace_back(b.id, root);
    if (auto root = b.dir + "/" + dirs.impl; holds_files(root)) impl_roots_.emplace_back(b.id, root);
  }
  std::sort(api_roots_.begin(), api_roots_.end());
  std::sort(impl_roots_.begin(), impl_roots_.end());
}

void CodeMap::read_symbols() {
  for (const auto& f : facts.files) {
    auto it = facts.facts.find(f.path);
    if (it == facts.facts.end()) continue;
    for (const auto& s : it->second.symbols) {
      own_names[f.block].insert(s.name);
      // api/ files and headers export everything they declare; a file of a language without headers
      // exports what the language makes public (ADR 0051).
      if (f.role == "api" || s.exported) exported[f.block].push_back(&s);
    }
  }
  // A call is looked up by its name, not against every exported symbol of the project (ADR 0028).
  for (const auto& [blk, syms] : exported) {
    for (const auto* s : syms) {
      for (const auto& part : base::split(s->scope, ':')) scopes_[blk].insert(part);
      if (s->kind != "method" && s->kind != "function" && s->kind != "var") scopes_[blk].insert(s->name);
      if (s->kind != "method" && s->kind != "function" && s->kind != "command") continue;
      auto& v = fn_owners_[s->name];
      if (v.empty() || v.back() != blk) v.push_back(blk);
    }
  }
}

// The block and role of a file are those of the file itself, never those of the root it was reached
// through: "../../other/api/x.hpp" from one block's api/ root lands in another block's api/.
CodeMap::Target CodeMap::target_of(const std::string& path, const std::string& root_block, const std::string& root_role) const {
  const auto* f = file(path);
  if (f != nullptr && !f->block.empty()) return {f->block, f->role.empty() ? root_role : f->role, path};
  return {root_block, root_role, path};
}

std::vector<CodeMap::Target> CodeMap::included(const CodeFile& from, const std::string& inc, bool system) const {
  std::vector<Target> cands;
  auto rel = (fs::path(from.path).parent_path() / inc).lexically_normal().generic_string();
  if (known.contains(rel)) {
    const auto* f = file(rel);
    return {Target{f->block, f->role, rel}};
  }
  auto add = [&](Target t) {
    if (std::none_of(cands.begin(), cands.end(), [&](const Target& c) { return c.path == t.path; })) cands.push_back(std::move(t));
  };
  for (const auto& [blk, root] : api_roots_) {
    auto p = (fs::path(root) / inc).lexically_normal().generic_string();
    if (known.contains(p)) add(target_of(p, blk, "api"));
  }
  for (const auto& [blk, root] : impl_roots_) {
    auto p = (fs::path(root) / inc).lexically_normal().generic_string();
    if (known.contains(p)) add(target_of(p, blk, "impl"));
  }
  // A path that climbs out with "../" (BUG-01): the compiler finds it from some folder on its search
  // path, Karkas may not know which. Without the leading "../" segments it is a path suffix: a single
  // file of the project ending in it is the file the include means.
  if (cands.empty() && !system && inc.starts_with("../")) {
    std::string_view tail(inc);
    while (tail.starts_with("../")) tail.remove_prefix(3);
    while (tail.starts_with("./")) tail.remove_prefix(2);
    if (!tail.empty() && tail.find("../") == std::string_view::npos) {
      const std::string suffix = "/" + std::string(tail);
      const std::string* hit = nullptr;
      int n = 0;
      for (const auto& p : known) {
        if (p == tail || p.ends_with(suffix)) {
          hit = &p;
          ++n;
        }
      }
      if (n == 1) {
        const auto* f = file(*hit);
        if (f != nullptr && !f->block.empty()) add(Target{f->block, f->role, *hit});
      }
    }
  }
  // Imported code: include paths come from the project's own build; match a unique
  // file of an imported block by its path suffix.
  if (cands.empty() && !system) {
    const CodeFile* hit = nullptr;
    int n = 0;
    auto same_name = external_by_name_.find(fs::path(inc).filename().string());
    if (same_name != external_by_name_.end()) {
      for (const auto* f : same_name->second) {
        if (f->path == inc || f->path.ends_with("/" + inc)) {
          hit = f;
          ++n;
        }
      }
    }
    if (n == 1) cands.push_back({hit->block, hit->role, hit->path});
  }
  return cands;
}

std::vector<CodeMap::Target> CodeMap::imported(const CodeFile& from, const std::string& target) const {
  std::vector<Target> cands;
  const auto* lang = project::language_of(from.path);
  if (lang == nullptr) return cands;
  for (const auto& p : resolve_import(*lang, from.path, target, path_index_)) {
    const auto* f = file(p);
    if (f == nullptr) continue;
    std::string role = f->role;
    if (project::is_contract_file(p) && f->role != "test" && f->role != "mock") role = "api";
    cands.push_back({f->block, role, p});
  }
  return cands;
}

const std::vector<std::string>& CodeMap::owners_of(const std::string& function) const {
  static const std::vector<std::string> kNone;
  auto it = fn_owners_.find(function);
  return it == fn_owners_.end() ? kNone : it->second;
}

bool CodeMap::may_mean(const RefFact& call, const std::string& block) const {
  if (call.scope.empty()) return true;
  if (call.scope == "::") {
    const auto it = exported.find(block);
    return it != exported.end() && std::any_of(it->second.begin(), it->second.end(), [&](const SymbolFact* s) {
      return s->name == call.target && s->scope.empty();
    });
  }
  const auto parts = base::split(call.scope.substr(0, call.scope.find('<')), ':');
  const auto it = scopes_.find(block);
  return parts.empty() || (it != scopes_.end() && it->second.contains(parts.back()));
}

bool CodeMap::makes_data_for(const project::Block& b, const std::string& maker) {
  if (!project::flat_blocks(schema.project)) return false;
  auto [it, fresh] = makers_.try_emplace(b.id);
  if (fresh) {
    for (const auto& h : project::handed_data(schema, b)) it->second.insert(h.source);
  }
  return it->second.contains(maker);
}

bool CodeMap::declares_type(const std::string& block, const std::string& name) const {
  auto it = exported.find(block);
  if (it == exported.end()) return false;
  return std::any_of(it->second.begin(), it->second.end(), [&](const SymbolFact* s) {
    return s->name == name && (s->kind == "class" || s->kind == "struct" || s->kind == "enum" || s->kind == "alias");
  });
}

bool CodeMap::untyped(const std::string& block) const {
  static const std::set<std::string> kUntyped = {"javascript", "python", "ruby", "lua", "perl", "php", "bash", "r", "julia", "elixir", "erlang", "clojure"};
  auto it = std::find_if(facts.files.begin(), facts.files.end(), [&](const CodeFile& f) {
    return f.block == block && f.role != "test" && project::language_of(f.path) != nullptr;
  });
  const auto* lang = it == facts.files.end() ? nullptr : project::language_of(it->path);
  return lang != nullptr && kUntyped.contains(lang->id);
}

}  // namespace kk::analysis
