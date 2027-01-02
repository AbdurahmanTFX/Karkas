#include "import_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

// Folder names that only separate headers from sources: "src/active/hpp/cat.hpp" and
// "src/active/cat.cpp" are the same module of the area "src/active".
bool is_layout_dir(const std::string& name) {
  static const std::set<std::string> names = {"hpp",    "h",      "hh",     "include", "inc",     "headers",
                                              "header", "src",    "source", "sources", "impl",    "api",
                                              "public", "private", "detail", "internal"};
  return names.contains(base::to_lower(name));
}

// The class or namespace path of a symbol without template arguments: "leveldb::SkipList<Key, Cmp>" →
// "leveldb::SkipList". A definition out of its class (SkipList<Key, Cmp>::Insert) then matches its declaration.
std::string plain_scope(std::string_view scope) {
  std::string out;
  int depth = 0;
  for (char c : scope) {
    if (c == '<') ++depth;
    if (depth == 0 && c != ' ') out += c;
    if (c == '>' && depth > 0) --depth;
  }
  return out;
}

bool public_symbol(const analysis::SymbolFact& s) { return s.access.empty() || s.access == "public"; }

}  // namespace

bool Import::has(const Module& m, bool header) const {
  return std::any_of(m.files.begin(), m.files.end(), [&](std::size_t i) { return files[i].header == header; });
}

bool Import::defines_main(const Module& m) const {
  return std::any_of(m.files.begin(), m.files.end(), [&](std::size_t i) {
    return std::any_of(files[i].facts.symbols.begin(), files[i].facts.symbols.end(), [](const analysis::SymbolFact& s) {
      return s.name == "main" && s.kind == "function" && s.scope.empty();
    });
  });
}

bool Import::schema_has_entry() const {
  return std::any_of(schema.blocks.begin(), schema.blocks.end(), [](const project::Block& b) { return b.kind == project::BlockKind::Entry; });
}

std::string area_of(const std::string& rel) {
  std::vector<std::string> parts;
  for (const auto& c : fs::path(rel).parent_path()) parts.push_back(c.string());
  while (!parts.empty() && is_layout_dir(parts.back())) parts.pop_back();
  return base::join(parts, "/");
}

// Code files not owned by any block yet.
std::vector<fs::path> Import::code_files() {
  std::set<std::string> claimed;
  for (const auto& f : analysis::collect_code_files(schema)) claimed.insert(f.path);
  std::string blocks_rel = schema.blocks_root() == root ? "" : base::rel_str(root, schema.blocks_root());
  std::error_code ec, failed;
  std::vector<fs::path> paths;
  for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const auto& p = it->path();
    auto name = p.filename().string();
    auto rel = base::rel_str(root, p);
    if (it->is_directory(ec)) {
      bool user_excluded = std::any_of(opts.exclude.begin(), opts.exclude.end(), [&](const std::string& e) {
        auto x = std::string(base::trim(e));
        while (x.ends_with('/')) x.pop_back();
        return rel == x || rel.starts_with(x + "/");
      });
      bool skip = name.starts_with(".") || project::is_build_dir(p) || rel == "cmake" || rel == blocks_rel ||
                  fs::exists(p / "project.ksl", failed) || user_excluded;
      if (!skip && project::is_foreign_dir(name)) {
        skip = true;
        bool has_code = false;
        for (auto in = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec);
             in != fs::recursive_directory_iterator() && !has_code; in.increment(ec)) {
          if (ec) break;
          has_code = in->is_regular_file(ec) && project::is_project_code(schema.project, in->path());
        }
        if (has_code) plan.skipped.push_back(rel);
      } else if (user_excluded) {
        plan.skipped.push_back(rel);
      }
      if (skip) it.disable_recursion_pending();
      continue;
    }
    // Code of the project's languages (`lang` of project.ksl, ADR 0051).
    if (it->is_regular_file(ec) && project::is_project_code(schema.project, p) && !claimed.contains(rel)) paths.push_back(p);
  }
  std::sort(paths.begin(), paths.end());
  // Test programs next to the code stay in the project's own suite, like test folders (docs/adr/0048).
  {
    std::set<std::string> header_stems;
    for (const auto& p : paths) {
      if (project::is_interface_file(p)) header_stems.insert(p.stem().string());
    }
    std::erase_if(paths, [&](const fs::path& p) {
      if (!project::is_test_source(p) || header_stems.contains(p.stem().string())) return false;
      plan.tests.push_back(base::rel_str(root, p));
      return true;
    });
  }
  return paths;
}

void Import::read_files() {
  analysis::CodeAnalyzer analyzer;
  std::vector<std::pair<fs::path, std::string>> texts;
  std::vector<analysis::Source> sources;
  for (const auto& p : code_files()) {
    auto text = base::read_file(p);
    if (!text) continue;
    if (const auto* lang = project::language_of(p); lang != nullptr && lang->id == "cpp") sources.push_back({base::rel_str(root, p), analysis::includes_in(*text)});
    texts.emplace_back(p, std::move(*text));
  }
  auto built = analysis::files_as_built(root, project::load_config(root).value_or(project::Config{}), sources);
  for (auto& [p, text] : texts) {
    SourceFile f;
    f.path = base::rel_str(root, p);
    f.header = project::is_interface_file(p);
    const auto* lang = project::language_of(p);
    f.split = lang == nullptr || lang->split_interface;
    f.text = std::move(text);
    if (const auto it = built.find(f.path); it != built.end()) f.build = std::make_shared<const analysis::FileBuild>(std::move(it->second));
    analysis::CodeFile cf;
    cf.path = f.path;
    cf.role = f.header ? "api" : "impl";
    cf.build = f.build;
    f.facts = analyzer.analyze(cf, f.text);
    files.push_back(std::move(f));
  }
}

void Import::merge(std::size_t from, std::size_t into) {
  for (auto i : mods[from].files) mods[into].files.push_back(i);
  mods[from].files.clear();
  mods[from].merged = true;
}

// Modules: files of one area with one stem; then lone headers and lone sources with a
// unique common stem; then sources that only define what one module's header declares.
void Import::find_modules() {
  std::map<std::pair<std::string, std::string>, std::size_t> by_key;
  for (std::size_t i = 0; i < files.size(); ++i) {
    // The module's name: the file's stem; the folder's name for a Go package and for the files that
    // stand for their folder (index.ts, mod.rs, __init__.py, init.lua).
    fs::path fp(files[i].path);
    std::string stem = fp.stem().string();
    if (stem.ends_with(".d")) stem.resize(stem.size() - 2);  // index.d.ts
    const auto* lang = project::language_of(fp);
    const auto folder = fp.parent_path().filename().string();
    if (!folder.empty() && ((lang != nullptr && lang->package_is_folder) || stem == "index" || stem == "mod" || stem == "__init__" ||
                            (stem == "init" && lang != nullptr && lang->id == "lua"))) {
      stem = folder;
    }
    auto key = std::make_pair(area_of(files[i].path), stem);
    auto [it, fresh] = by_key.emplace(key, mods.size());
    if (fresh) mods.push_back(Module{key.first, key.second, {}, {}});
    mods[it->second].files.push_back(i);
  }
  std::map<std::string, std::vector<std::size_t>> lone_h, lone_s;
  for (std::size_t m = 0; m < mods.size(); ++m) {
    if (has(mods[m], true) && !has(mods[m], false)) lone_h[mods[m].stem].push_back(m);
    if (has(mods[m], false) && !has(mods[m], true)) lone_s[mods[m].stem].push_back(m);
  }
  for (const auto& [stem, hs] : lone_h) {
    auto it = lone_s.find(stem);
    if (hs.size() == 1 && it != lone_s.end() && it->second.size() == 1) merge(hs[0], it->second[0]);
  }
  for (std::size_t s = 0; s < mods.size(); ++s) {
    if (mods[s].merged || has(mods[s], true) || defines_main(mods[s])) continue;
    // Names with their class or namespace: CacheTest::Insert is not SkipList::Insert.
    auto key = [](const analysis::SymbolFact& sym) { return plain_scope(sym.scope) + "::" + sym.name; };
    std::set<std::string> defined;
    for (auto i : mods[s].files) {
      for (const auto& sym : files[i].facts.symbols) {
        if (sym.kind == "function" || sym.kind == "method") defined.insert(key(sym));
      }
    }
    std::vector<std::size_t> owners;
    for (std::size_t m = 0; m < mods.size(); ++m) {
      if (m == s || mods[m].merged || !has(mods[m], true)) continue;
      bool declares = std::any_of(mods[m].files.begin(), mods[m].files.end(), [&](std::size_t i) {
        return files[i].header && std::any_of(files[i].facts.symbols.begin(), files[i].facts.symbols.end(),
                                               [&](const analysis::SymbolFact& sym) { return defined.contains(key(sym)); });
      });
      if (declares) owners.push_back(m);
    }
    if (owners.size() == 1) merge(s, owners[0]);
  }
  for (std::size_t m = 0; m < mods.size(); ++m) {
    if (mods[m].merged) continue;
    std::sort(mods[m].files.begin(), mods[m].files.end());
    // The area of a module is where its sources are.
    for (auto i : mods[m].files) {
      if (!files[i].header) {
        mods[m].area = area_of(files[i].path);
        break;
      }
    }
    mods[m].name = base::to_ident(mods[m].stem);
    if (mods[m].name.empty()) mods[m].name = "module";
    for (auto i : mods[m].files) module_of_file[i] = m;
    live.push_back(m);
  }
}

// The public api of each module (its headers) and every name it declares.
void Import::read_api() {
  for (auto m : live) {
    auto& mod = mods[m];
    for (auto i : mod.files) {
      for (const auto& s : files[i].facts.symbols) {
        mod.own.insert(s.name);
        // C/C++: the public declarations of headers; other languages: what the language makes public.
        if (files[i].split ? (!files[i].header || !public_symbol(s)) : !s.exported) continue;
        if (s.kind == "function" || s.kind == "method" || s.kind == "command") {
          if (s.name == "main" || s.name == "operator" || s.name.starts_with("~")) continue;
          auto port = base::to_ident(s.name);
          if (port.empty()) continue;
          mod.fns.emplace(s.name, port);
          if (!mod.port_of.contains(port)) {
            mod.port_of[port] = &s;
            mod.port_order.push_back(port);
          }
        } else if ((s.kind == "class" || s.kind == "struct" || s.kind == "enum" || s.kind == "alias") &&
                   std::find(mod.types.begin(), mod.types.end(), s.name) == mod.types.end() &&
                   (s.scope.empty() || s.access.empty())) {
          mod.types.push_back(s.name);
        }
      }
    }
  }
}

// The entry: the module with main() (the shallowest one when there are several).
void Import::find_entry() {
  for (auto m : live) {
    if (!defines_main(mods[m])) continue;
    if (schema_has_entry()) {
      plan.warnings.push_back(fmt::format("{} defines main(), but the schema already has an entry block: imported as a leaf",
                                          files[mods[m].files.front()].path));
      continue;
    }
    if (entry == SIZE_MAX || std::count(mods[m].area.begin(), mods[m].area.end(), '/') <
                                 std::count(mods[entry].area.begin(), mods[entry].area.end(), '/')) {
      if (entry != SIZE_MAX) plan.warnings.push_back(fmt::format("several main(): {} imported as a leaf", mods[entry].stem));
      entry = m;
    } else {
      plan.warnings.push_back(fmt::format("several main(): {} imported as a leaf", mods[m].stem));
    }
  }
  if (entry == SIZE_MAX && !schema_has_entry()) entry_without_main();
}

// Languages without main() start elsewhere (MLANG-04): a Python file with `if __name__ == "__main__":`,
// a __main__.py, then a main.* / index.* / app.* of a language without headers — the shallowest one,
// in that order. C and C++ start only in main().
void Import::entry_without_main() {
  static const std::regex py_main(R"(if\s+__name__\s*==\s*['"]__main__['"]\s*:)");
  auto rank_of = [&](const Module& m) -> std::pair<int, std::string> {
    int best = INT_MAX;
    std::string why;
    for (auto i : m.files) {
      const auto& f = files[i];
      if (f.split || f.header) continue;
      auto p = fs::path(f.path);
      auto stem = base::to_lower(p.stem().string());
      auto ext = base::to_lower(p.extension().string());
      int r = INT_MAX;
      std::string w;
      if (ext == ".py" && std::regex_search(f.text, py_main)) {
        r = 0;
        w = "if __name__ == \"__main__\"";
      } else if (stem == "__main__") {
        r = 0;
        w = "__main__";
      } else if (stem == "main") {
        r = 1;
        w = p.filename().string();
      } else if (stem == "index") {
        r = 2;
        w = p.filename().string();
      } else if (stem == "app") {
        r = 3;
        w = p.filename().string();
      }
      if (r < best) {
        best = r;
        why = w;
      }
    }
    return {best, why};
  };
  int best = INT_MAX;
  for (auto m : live) {
    auto [r, why] = rank_of(mods[m]);
    if (r == INT_MAX) continue;
    auto depth = [&](std::size_t x) { return std::count(mods[x].area.begin(), mods[x].area.end(), '/'); };
    if (entry == SIZE_MAX || r < best || (r == best && depth(m) < depth(entry))) {
      entry = m;
      best = r;
      entry_why = why;
    }
  }
}

}  // namespace kk::edit
