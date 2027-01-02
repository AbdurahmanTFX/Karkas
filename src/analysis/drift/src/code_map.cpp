#include "code_map.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/commands.hpp"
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
  for (const auto& [roots, role] : {std::pair(&api_roots_, "api"), std::pair(&impl_roots_, "impl")}) {
    for (const auto& [blk, root] : *roots) {
      for (auto it = known.lower_bound(root + "/"); it != known.end() && it->starts_with(root + "/"); ++it) {
        auto& targets = below_roots_[it->substr(root.size() + 1)];
        if (std::ranges::none_of(targets, [&](const Target& t) { return t.path == *it; })) targets.push_back(target_of(*it, blk, role));
      }
    }
  }
}

void CodeMap::read_symbols() {
  for (const auto& f : facts.files) {
    auto it = facts.facts.find(f.path);
    if (it == facts.facts.end()) continue;
    for (const auto& s : it->second.symbols) {
      own_names[f.block].insert(s.name);
      // api/ files and headers export everything they declare; a file of a language without headers
      // exports what the language makes public (ADR 0051).
      if (f.role == "test" || (f.role != "api" && !s.exported)) continue;  // what tests share is no part of the block
      exported[f.block].push_back(&s);
      shown_in_[f.block].insert(f.path);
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
  // The build knows where it looks (docs/adr/0133). Nothing: it finds another file, one that is not the project's.
  if (from.build) {
    if (const auto it = from.build->includes.find(system ? "<" + inc + ">" : "\"" + inc + "\""); it != from.build->includes.end()) {
      for (const auto& path : it->second) {
        if (const auto* f = file(path); f != nullptr) cands.push_back({f->block, f->role, path});
      }
      return cands;
    }
  }
  auto rel = (fs::path(from.path).parent_path() / inc).lexically_normal().generic_string();
  if (known.contains(rel)) {
    const auto* f = file(rel);
    return {Target{f->block, f->role, rel}};
  }
  auto add = [&](Target t) {
    if (std::none_of(cands.begin(), cands.end(), [&](const Target& c) { return c.path == t.path; })) cands.push_back(std::move(t));
  };
  const auto plain = fs::path(inc).lexically_normal().generic_string();
  if (!plain.starts_with("..")) {
    if (const auto it = below_roots_.find(plain); it != below_roots_.end()) cands = it->second;
  } else {  // it leaves the root: into which folder depends on the root
    for (const auto& [roots, role] : {std::pair(&api_roots_, "api"), std::pair(&impl_roots_, "impl")}) {
      for (const auto& [blk, root] : *roots) {
        auto p = (fs::path(root) / inc).lexically_normal().generic_string();
        if (known.contains(p)) add(target_of(p, blk, role));
      }
    }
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

const CodeMap::Names& CodeMap::names_in(const std::string& block) {
  auto [it, fresh] = named_.try_emplace(block);
  if (!fresh) return it->second;
  const auto add = [&](const std::string& name) {
    for (auto& word : base::split(base::replace_all(name, ".", ":"), ':')) it->second.all.insert(std::move(word));
  };
  for (const auto& f : facts.files) {
    const auto x = f.block == block && f.role != "test" && f.role != "mock" ? facts.facts.find(f.path) : facts.facts.end();
    if (x == facts.facts.end()) continue;
    for (const auto& r : x->second.refs) {
      if (r.kind == "call") add(r.scope.empty() ? r.target : r.scope + ":" + r.target);
      if (r.kind != "include" && r.kind != "import") continue;
      for (const auto& t : r.kind == "include" ? included(f, r.target, r.system) : imported(f, r.target)) it->second.blocks.insert(t.block);
    }
    for (const auto& d : x->second.defs) {
      for (const auto* list : {&d.uses, &d.calls}) std::ranges::for_each(*list, add);
      for (const auto& c : d.calls) {
        const auto last = c.find_last_of(".:");
        auto& kind = last == std::string::npos ? it->second.bare : c.starts_with("this.") ? it->second.own : it->second.others;
        kind.insert(last == std::string::npos ? c : c.substr(last + 1));
      }
    }
  }
  return it->second;
}

bool CodeMap::likely_means(const RefFact& call, const CodeFile& from, const std::string& block) {
  if (!may_mean(call, block)) return false;
  const auto it = exported.find(block);
  if (!call.scope.empty() || it == exported.end() || allowed[from.block].contains(block)) return true;
  if (!can_call(from, block) || is_local(call, from)) return false;
  const auto& names = names_in(from.block);
  const bool bare = names.bare.contains(call.target);
  if (names.own.contains(call.target) && !bare && !names.others.contains(call.target)) return false;
  const auto* language = project::language_of(from.path);
  const bool of_object = language != nullptr && language->id == "cpp" && !bare && names.others.contains(call.target);
  return std::ranges::any_of(it->second, [&](const SymbolFact* s) {
    if (s->name != call.target || (s->kind != "method" && s->kind != "function" && s->kind != "command")) return false;
    const auto scope = base::split(s->scope, ':');
    if (s->kind != "method" || scope.empty()) return !of_object && (call.on.empty() || is_block(call.on, from, block));
    return bare || names.blocks.contains(block) || names.all.contains(scope.back());
  });
}

bool CodeMap::can_call(const CodeFile& from, const std::string& block) const {
  static const std::map<std::string, std::string> kFamily = {{"typescript", "javascript"}, {"objc", "cpp"}, {"kotlin", "java"}, {"scala", "java"}};
  const auto family = [](const std::string& path) {
    const auto* l = project::language_of(path);
    if (l == nullptr) return std::string();
    const auto it = kFamily.find(l->id);
    return it == kFamily.end() ? l->id : it->second;
  };
  const auto mine = family(from.path);
  const auto it = shown_in_.find(block);
  return mine.empty() || it == shown_in_.end() || std::ranges::any_of(it->second, [&](const std::string& p) {
    const auto its = family(p);
    return its.empty() || its == mine;
  });
}

bool CodeMap::is_block(const std::string& on, const CodeFile& from, const std::string& block) const {
  auto parts = base::split(on, '.');
  while (parts.size() > 1 && (parts.front() == "window" || parts.front() == "globalThis" || parts.front() == "crate")) parts.erase(parts.begin());
  const auto same = [](const std::string& code, std::string_view name) {  // viewScene and view_scene for view.scene; Math is no block math
    if (code == name) return true;
    if (code.empty() || std::isupper(static_cast<unsigned char>(code.front())) != 0) return false;
    const auto bare = [](std::string_view s) {
      auto low = base::to_lower(s);
      std::erase_if(low, [](char c) { return c == '_' || c == '-' || c == '.'; });
      return low;
    };
    return bare(code) == bare(name);
  };
  std::set<std::string> names;
  for (auto& part : base::split(block, '.')) names.insert(std::move(part));
  const auto last = std::string(project::last_segment(block));
  bool its = same(parts.back(), last) || same(parts.back(), block);
  if (const auto it = shown_in_.find(block); it != shown_in_.end()) {
    for (const fs::path path : it->second) {
      its = its || same(parts.back(), path.stem().string());
      for (const auto& folder : path.parent_path()) names.insert(folder.string());
    }
  }
  parts.pop_back();
  if (!its || std::ranges::any_of(parts, [&](const std::string& p) { return !names.contains(p); })) return false;
  // `import path from 'node:path'`: that one is somebody else's.
  const auto f = facts.facts.find(from.path);
  return f == facts.facts.end() || std::ranges::none_of(f->second.refs, [&](const RefFact& r) {
    if (r.kind != "import") return false;
    const auto name = r.target.substr(r.target.find_last_of("/:.") == std::string::npos ? 0 : r.target.find_last_of("/:.") + 1);
    return same(on.substr(on.rfind('.') == std::string::npos ? 0 : on.rfind('.') + 1), name) && imported(from, r.target).empty();
  });
}

bool CodeMap::is_local(const RefFact& call, const CodeFile& from) const {
  const auto* language = project::language_of(from.path);
  const auto f = facts.facts.find(from.path);
  if (!call.on.empty() || language == nullptr || language->id == "cpp" || f == facts.facts.end()) return false;
  const DefFact* around = nullptr;
  for (const auto& d : f->second.defs) {
    if (call.line >= d.from && call.line <= d.to && (around == nullptr || d.to - d.from <= around->to - around->from)) around = &d;
  }
  return around != nullptr && around->kind == "function" && !std::ranges::contains(around->calls, call.target);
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
