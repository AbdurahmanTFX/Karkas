#include "rules.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fmt/format.h>
#include <string_view>
#include <system_error>

#include "kk/code/cmake.hpp"
#include "kk/code/import.hpp"
#include "kk/code/lexical.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/model.hpp"
#include "kk/core/page.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/project_files.hpp"
#include "kk/core/text.hpp"
#include "kk/index/analyzer.hpp"

namespace kk::code::rules {

namespace fs = std::filesystem;

namespace {

// A statement only a JavaScript module may have, at the start of a line: export ..., import ... from (not the call
// import()). `masked`: the text without comments and string contents.
bool is_module(std::string_view masked) {
  for (std::size_t at = 0; at < masked.size();) {
    const auto end = std::min(masked.find('\n', at), masked.size());
    const auto line = core::trim(masked.substr(at, end - at));
    at = end + 1;
    for (std::string_view word : {"export", "import"}) {
      if (!line.starts_with(word) || line.size() == word.size()) continue;
      const auto rest = line.substr(word.size());
      const char next = core::trim(rest).empty() ? ' ' : core::trim(rest).front();
      const bool spaced = rest.front() == ' ' || rest.front() == '\t';
      if (next == '{' || next == '*' || (word == "import" && (next == '"' || next == '\''))) return true;
      if (spaced && (std::isalnum(static_cast<unsigned char>(next)) != 0 || next == '_' || next == '$')) return true;
    }
  }
  return false;
}

bool is_contract_test(std::string_view path) { return core::contains(path, "/tests/contract/"); }

}  // namespace

void tests(CodeMap& m, index::CheckOutput& out) {
  for (const auto& b : m.schema.blocks) {
    if (b.kind != core::BlockKind::Leaf || b.external()) continue;  // imported code has its own tests (or none)
    // Outside C/C++ the worker writes the tests with the code, in tests/unit/ (docs/adr/0086).
    const bool flat = core::flat_blocks(m.schema.project);
    bool tested = std::any_of(m.facts.files.begin(), m.facts.files.end(), [&](const index::CodeFile& f) {
      return f.block == b.id && (flat ? f.role == "test" : is_contract_test(f.path));
    });
    if (!tested) add(out, "D08", 'W', b.id, flat ? "leaf has no tests (tests/unit/)" : "leaf has no contract tests (tests/contract/)", b.dir, 0);
  }
}

void pages(CodeMap& m, index::CheckOutput& out) {
  // Elsewhere a server or a build decides where the files of a page are: a hint.
  const char page_severity = core::is_page_project(m.schema.project) ? 'E' : 'W';
  for (const auto& f : m.facts.files) {
    if (!core::is_html_file(f.path) || f.block.empty()) continue;
    for (const auto& r : core::page_refs(core::read_file(m.schema.root / f.path).value_or(""))) {
      const auto to = core::page_ref_file(f.path, r.target);
      if (to.empty()) continue;
      std::error_code ec;
      if (!fs::exists(m.schema.root / to, ec)) {
        add(out, "D11", page_severity, f.block, fmt::format("the page loads {}, which does not exist", r.target), f.path, r.line);
        continue;
      }
      const auto* lang = core::language_of(to);
      if (r.tag != "script" || r.module || lang == nullptr || lang->id != "javascript") continue;
      if (is_module(mask_code(*lang, core::read_file(m.schema.root / to).value_or(""), true))) {
        add(out, "D11", page_severity, f.block,
              fmt::format("the page loads {} as a classic script, but the file has import or export: the browser runs none of it; take them "
                          "out, or load it with type=\"module\" (a page opened from a file cannot load modules)", r.target),
              f.path, r.line);
      }
    }
  }
}

void orphans(CodeMap& m, index::CheckOutput& out) {
  for (const auto& f : m.facts.files) {
    if (f.role == "other" && !f.block.empty() && m.schema.find(f.block) != nullptr && m.schema.find(f.block)->has_code()) {
      add(out, "D06", 'W', f.block, "code file outside api/, impl/, tests/, mocks/ of its block", f.path, 0);
    }
  }
  std::error_code ec;
  auto root = m.schema.root;
  // An imported project: what import leaves out on purpose (test folders, test programs, vendored code)
  // is no orphan (docs/adr/0048).
  const bool imported = std::any_of(m.schema.blocks.begin(), m.schema.blocks.end(), [](const core::Block& b) { return b.external(); });
  for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const auto& p = it->path();
    auto name = p.filename().string();
    if (it->is_directory(ec)) {
      auto rel = core::rel_str(root, p);
      bool other_project = p != root && fs::exists(p / "project.ksl");
      if (name.starts_with(".") || core::is_build_dir(p) || name == "_deps" || name == "third_party" ||
          name == "external" || name == "node_modules" || rel == "cmake" || rel == "tests/integration" || other_project ||
          (imported && core::is_foreign_dir(name))) {
        it.disable_recursion_pending();
        continue;
      }
      // Inside a leaf folder everything is covered by the file list.
      bool leaf_dir = false;
      for (const auto& b : m.schema.blocks) leaf_dir = leaf_dir || (b.has_code() && b.dir == rel);
      if (leaf_dir) it.disable_recursion_pending();
      continue;
    }
    // Orphans are code of the project's languages (`lang` of project.ksl): a C++ project's build scripts
    // in Python are no orphans of it (ADR 0051).
    if (!it->is_regular_file(ec) || !core::is_project_code(m.schema.project, p)) continue;
    auto rel = core::rel_str(root, p);
    if (m.known.contains(rel) || (imported && core::is_test_source(p))) continue;
    add(out, "D06", 'W', "", "code file outside the block folders (orphan)", rel, 0);
  }
}

void generated_build(CodeMap& m, index::CheckOutput& out) {
  auto cm = m.schema.root / "CMakeLists.txt";
  if (fs::exists(cm)) {
    auto text = core::read_file(cm);
    if (text) {
      auto h = cmake_hashes(*text);
      if (h.generated && h.declared != h.actual) {
        add(out, "D07", 'E', "", "generated CMakeLists.txt was edited by hand (put additions into cmake/user.cmake)",
              "CMakeLists.txt", 0);
      } else if (h.generated && *text != gen_cmake(m.schema)) {
        add(out, "D07", 'W', "", "CMakeLists.txt is out of date with the schema: run karkas gen cmake", "CMakeLists.txt", 0);
      }
    }
  }
}

}  // namespace kk::code::rules
