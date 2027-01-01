#include "kk/analysis/cmake.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fmt/format.h>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/target_template.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kHashPrefix = "# karkas-hash: ";

const std::set<std::string>& reserved_targets() {
  static const std::set<std::string> s = {"all", "clean", "install", "test", "help", "package", "edit_cache",
                                          "rebuild_cache", "list_install_components", "kk_doctest", "kk_doctest_main"};
  return s;
}

// The glob patterns of the sources has_cpp() counts, so a folder it calls non-empty never gives
// an empty list.
std::string sources_glob(const std::string& dir) { return fmt::format("\"{0}/*.cpp\" \"{0}/*.cc\" \"{0}/*.cxx\"", dir); }

// The test sources of a block: those that share one doctest program, by kind folder, and those
// with a main() of their own. A standalone test linked into the doctest program breaks the build
// of the whole project ("multiple definition of main"): flappy-karkas's app had two, written
// while Karkas built no tests of an entry block. Each such file is a program of its own.
struct TestSources {
  std::set<std::string> doctest_kinds;  // "contract", "unit": folders with doctest sources
  std::vector<fs::path> standalone;     // sources with their own main(), sorted
};

TestSources scan_tests(const fs::path& tests_dir) {
  TestSources out;
  static const std::regex own_main(R"((\bint\s+main\s*\()|DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN)");
  std::error_code ec;
  if (!fs::is_directory(tests_dir, ec)) return out;
  for (auto it = fs::recursive_directory_iterator(tests_dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec)) continue;
    auto ext = it->path().extension().string();
    if (ext != ".cpp" && ext != ".cc" && ext != ".cxx") continue;
    auto text = base::read_file(it->path());
    if (text && std::regex_search(*text, own_main)) {
      out.standalone.push_back(it->path());
      continue;
    }
    auto rel = it->path().lexically_relative(tests_dir);
    auto first = rel.begin() == rel.end() ? std::string() : rel.begin()->string();
    if (first == "contract" || first == "unit") out.doctest_kinds.insert(first);
  }
  std::sort(out.standalone.begin(), out.standalone.end());
  return out;
}

// "unit" or "contract" by the folder under tests/ ("unit" for anything else).
std::string test_kind(const fs::path& tests_dir, const fs::path& file) {
  auto rel = file.lexically_relative(tests_dir);
  return rel.begin() != rel.end() && rel.begin()->string() == "contract" ? "contract" : "unit";
}

std::string ident(std::string_view name) {
  std::string out;
  for (char c : name) out += (std::isalnum(static_cast<unsigned char>(c)) != 0) ? c : '_';
  return out;
}

std::string labels(const project::Schema& s, const std::string& id) {
  std::vector<std::string> l = {id};
  for (const auto& a : s.ancestors(id)) l.push_back(a);
  return base::join(l, ";");
}

// Targets a block links to: one per link of the consumer card (5.5), deduplicated.
std::vector<std::string> deps_of(const project::Schema& s, const project::Block& b) {
  std::set<std::string> out;
  for (const auto& id : project::allowed_api_blocks(s, b.id)) {
    const auto* x = s.find(id);
    if (x != nullptr && x->has_code()) out.insert(cmake_target(id));
  }
  return {out.begin(), out.end()};
}

}  // namespace

std::string cmake_target(std::string_view id) {
  auto t = project::target_name(id);
  return reserved_targets().contains(t) ? "blk_" + t : t;
}

std::string gen_cmake(const project::Schema& s) {
  std::string std_ver = "20";
  if (s.project.std.set) {
    auto v = s.project.std.value;
    auto pos = v.find_first_of("0123456789");
    if (pos != std::string::npos) std_ver = v.substr(pos);
  }
  std::string body;
  body += base::target_template("cmake_preamble.cmake", {{"project", s.project.name}, {"std", std_ver}}).value_or("");
  const auto& dirs = s.project.dirs;
  auto rel = [&](const project::Block& b, const std::string& sub) { return "${CMAKE_CURRENT_SOURCE_DIR}/" + b.dir + "/" + sub; };
  // The test programs of a leaf or the entry: one doctest program for the sources that share
  // doctest's main (created only when its glob finds sources at configure time: a folder emptied
  // after this file was written must not stop the configure of the whole project), and one
  // program per standalone test (its own main(); passes with exit code 0).
  auto test_programs = [&](const project::Block& b, const std::string& t, const std::string& var, const std::string& extra,
                           const std::vector<std::string>& includes, const std::vector<std::string>& deps) {
    std::string out;
    auto tests_dir = s.root / b.dir / dirs.tests;
    if (!project::has_cpp(tests_dir)) return out;
    auto src = scan_tests(tests_dir);
    std::string inc;
    for (const auto& i : includes) inc += " \"" + i + "\"";
    std::string with_extra = extra.empty() ? "" : " " + extra;
    out += fmt::format("file(GLOB_RECURSE {} CONFIGURE_DEPENDS {})\n", var, sources_glob(rel(b, dirs.tests)));
    for (const auto& f : src.standalone) {
      out += fmt::format("list(REMOVE_ITEM {} \"${{CMAKE_CURRENT_SOURCE_DIR}}/{}\")\n", var, base::rel_str(s.root, f));
    }
    out += fmt::format("if({})\n", var);
    out += fmt::format("add_executable({}_tests ${{{}}}{})\n", t, var, with_extra);
    out += fmt::format("target_include_directories({}_tests PRIVATE{})\n", t, inc);
    std::vector<std::string> tdeps = deps;
    tdeps.push_back("kk_doctest_main");
    out += fmt::format("target_link_libraries({}_tests PRIVATE {})\n", t, base::join(tdeps, " "));
    out += fmt::format("kk_probes({}_tests)\n", t);
    for (const char* kind : {"contract", "unit"}) {
      if (!src.doctest_kinds.contains(kind)) continue;
      // "?" for the slashes: with ccache on Windows __FILE__ is "..\\blocks\\x\\tests\\unit\\a.cpp", and a filter that matches no
      // file runs no case and passes (docs/adr/0084).
      out += fmt::format("add_test(NAME {}/{} COMMAND {}_tests \"-sf=*?{}?{}?*\")\n", b.id, kind, t,
                         base::replace_all(dirs.tests, "/", "?"), kind);
      out += fmt::format("set_tests_properties({}/{} PROPERTIES LABELS \"{}\")\n", b.id, kind, labels(s, b.id));
    }
    out += "endif()\n";
    std::set<std::string> used = {t + "_tests", t + "_integration"};
    for (const auto& f : src.standalone) {
      auto name = t + "_" + ident(f.stem().string());
      for (int n = 2; used.contains(name); ++n) name = t + "_" + ident(f.stem().string()) + "_" + std::to_string(n);
      used.insert(name);
      auto test = fmt::format("{}/{}:{}", b.id, test_kind(tests_dir, f), f.stem().string());
      out += fmt::format("add_executable({} \"${{CMAKE_CURRENT_SOURCE_DIR}}/{}\"{})\n", name, base::rel_str(s.root, f), with_extra);
      out += fmt::format("target_include_directories({} PRIVATE{})\n", name, inc);
      if (!deps.empty()) out += fmt::format("target_link_libraries({} PRIVATE {})\n", name, base::join(deps, " "));
      out += fmt::format("kk_probes({})\n", name);
      out += fmt::format("add_test(NAME {} COMMAND {})\n", test, name);
      out += fmt::format("set_tests_properties({} PROPERTIES LABELS \"{}\")\n", test, labels(s, b.id));
    }
    return out;
  };
  std::vector<std::string> leaf_targets;
  for (const auto& b : s.blocks) {
    if (b.kind != project::BlockKind::Leaf && b.kind != project::BlockKind::Shared) continue;
    if (b.external()) continue;  // imported code: the project builds it itself (docs/adr/0009)
    auto t = cmake_target(b.id);
    leaf_targets.push_back(t);
    auto deps = deps_of(s, b);
    bool impl = project::has_cpp(s.root / b.dir / dirs.impl);
    body += fmt::format("\n# --- {} ({}): {}\n", b.id, b.kind_name(), b.purpose.value);
    if (impl) {
      body += fmt::format("file(GLOB_RECURSE _src CONFIGURE_DEPENDS {})\n", sources_glob(rel(b, dirs.impl)));
      body += fmt::format("add_library({} STATIC ${{_src}})\n", t);
      body += fmt::format("target_include_directories({} PUBLIC \"{}\" PRIVATE \"{}\")\n", t, rel(b, dirs.api), rel(b, dirs.impl));
      if (!deps.empty()) body += fmt::format("target_link_libraries({} PRIVATE {})\n", t, base::join(deps, " "));
      body += fmt::format("kk_probes({})\n", t);
    } else {
      body += fmt::format("add_library({} INTERFACE)\n", t);
      body += fmt::format("target_include_directories({} INTERFACE \"{}\")\n", t, rel(b, dirs.api));
      if (!deps.empty()) body += fmt::format("target_link_libraries({} INTERFACE {})\n", t, base::join(deps, " "));
    }
    std::vector<std::string> tdeps = {t};
    tdeps.insert(tdeps.end(), deps.begin(), deps.end());
    body += test_programs(b, t, "_tests", "", {rel(b, dirs.mocks), rel(b, dirs.impl)}, tdeps);
  }
  for (const auto& b : s.blocks) {
    if (b.kind != project::BlockKind::Group) continue;
    auto t = cmake_target(b.id);
    std::vector<std::string> kids;
    for (const auto& c : b.children) {
      const auto* cb = s.find(c);
      if (cb != nullptr && cb->kind != project::BlockKind::Entry) kids.push_back(cmake_target(c));
    }
    body += fmt::format("\n# --- {} (group): {}\nadd_library({} INTERFACE)\n", b.id, b.purpose.value, t);
    if (!kids.empty()) body += fmt::format("target_link_libraries({} INTERFACE {})\n", t, base::join(kids, " "));
    auto integ = s.root / "tests" / "integration" / b.id;
    if (project::has_cpp(integ)) {
      std::set<std::string> deps = {t};
      for (const auto& a : project::allowed_api_blocks(s, b.id)) {
        const auto* x = s.find(a);
        if (x != nullptr && x->has_code()) deps.insert(cmake_target(a));
      }
      body += fmt::format("file(GLOB_RECURSE _itests CONFIGURE_DEPENDS {})\n",
                          sources_glob("${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/" + b.id));
      body += "if(_itests)\n";
      body += fmt::format("add_executable({}_integration ${{_itests}})\n", t);
      body += fmt::format("target_link_libraries({}_integration PRIVATE {} kk_doctest_main)\n", t,
                          base::join({deps.begin(), deps.end()}, " "));
      body += fmt::format("add_test(NAME {}/integration COMMAND {}_integration)\n", b.id, t);
      body += fmt::format("set_tests_properties({}/integration PROPERTIES LABELS \"{}\")\n", b.id, labels(s, b.id));
      body += "endif()\n";
    }
  }
  for (const auto& b : s.blocks) {
    if (b.kind != project::BlockKind::Entry) continue;
    if (b.external()) continue;  // imported code: the project builds it itself (docs/adr/0009)
    auto t = cmake_target(b.id);
    body += fmt::format("\n# --- {} (entry): {}\n", b.id, b.purpose.value);
    if (project::has_cpp(s.root / b.dir / dirs.impl)) {
      body += fmt::format("file(GLOB_RECURSE _app CONFIGURE_DEPENDS {})\n", sources_glob(rel(b, dirs.impl)));
      body += fmt::format("add_executable({} ${{_app}})\n", t);
      body += fmt::format("set_target_properties({} PROPERTIES OUTPUT_NAME {})\n", t, s.project.name);
      body += fmt::format("target_include_directories({} PRIVATE \"{}\" \"{}\")\n", t, rel(b, dirs.api), rel(b, dirs.impl));
      if (!leaf_targets.empty()) body += fmt::format("target_link_libraries({} PRIVATE {})\n", t, base::join(leaf_targets, " "));
      body += fmt::format("kk_probes({})\n", t);
      // Unit tests of the composition root: its impl/ without main.cpp (main() lives there, see
      // skel_main.cpp) and the leaves it wires.
      if (project::has_cpp(s.root / b.dir / dirs.tests)) {
        body += "set(_app_lib ${_app})\n";
        body += "list(FILTER _app_lib EXCLUDE REGEX \"/main\\\\.(cpp|cc|cxx)$\")\n";
        body += test_programs(b, t, "_app_tests", "${_app_lib}", {rel(b, dirs.api), rel(b, dirs.impl)}, leaf_targets);
      }
    }
  }
  // What blocks of the library are linked with (docs/adr/0104): the shop writes the file.
  const bool library = std::ranges::any_of(s.blocks, [](const project::Block& b) { return b.from_shop().has_value(); });
  if (library) body += "\ninclude(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/library.cmake\" OPTIONAL)";
  body += "\ninclude(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/user.cmake\" OPTIONAL)\n";
  std::string head =
      "# Generated by `karkas gen cmake` from the schema (5.5). Do not edit: manual changes are\n"
      "# reported as drift D07. Put additions into cmake/user.cmake.\n";
  return head + std::string(kHashPrefix) + base::xxh3_hex(body) + "\n" + body;
}

CmakeHashes cmake_hashes(std::string_view text) {
  CmakeHashes h;
  auto pos = text.find(kHashPrefix);
  if (pos == std::string_view::npos) return h;
  auto eol = text.find('\n', pos);
  if (eol == std::string_view::npos) return h;
  h.generated = true;
  h.declared = std::string(base::trim(text.substr(pos + kHashPrefix.size(), eol - pos - kHashPrefix.size())));
  h.actual = base::xxh3_hex(text.substr(eol + 1));
  return h;
}

bool has_own_cmake(const fs::path& root) {
  auto text = base::read_file(root / "CMakeLists.txt");
  return text && !cmake_hashes(*text).generated;
}

bool built_by_cmake(const project::Project& p) {
  const auto& build = p.build.value;
  if (!p.build.set || build.starts_with("cmake")) return true;
  const auto words = base::split_ws(p.lang.value);
  const auto* main = words.empty() ? nullptr : project::language_by_id(base::to_lower(words.front()));
  if (words.empty() || (main != nullptr && main->id == "cpp")) return false;
  // The build of another main language says nothing of the C++ beside it, except where it is one that builds C++ too.
  static constexpr std::array<std::string_view, 8> kBuildCpp = {"meson", "xmake", "bazel", "scons", "ninja", "autotools", "make", "just"};
  return std::ranges::find(kBuildCpp, build) == kBuildCpp.end();
}

bool generates_cmake(const project::Schema& schema) {
  if (!project::project_has_cpp(schema.project) || !built_by_cmake(schema.project) || has_own_cmake(schema.root)) return false;
  bool imported = false, own = false;
  for (const auto& b : schema.blocks) {
    if (b.has_code()) (b.external() ? imported : own) = true;
  }
  return own || !imported;
}

std::vector<std::string> cmake_targets_of(const project::Schema& schema, std::string_view cmake_text, const std::vector<std::string>& blocks) {
  // The targets the file declares: add_library(<name> ...) and add_executable(<name> ...).
  std::set<std::string> declared;
  for (const auto& line : base::split(cmake_text, '\n')) {
    const auto t = base::trim(line);
    for (std::string_view head : {"add_library(", "add_executable("}) {
      if (!t.starts_with(head)) continue;
      auto rest = t.substr(head.size());
      auto end = rest.find_first_of(" )");
      if (end == std::string_view::npos || end == 0) continue;
      // An INTERFACE library (a header-only shared block) has nothing to build: no build names it.
      if (base::trim(rest.substr(end)).starts_with("INTERFACE")) continue;
      declared.emplace(rest.substr(0, end));
    }
  }
  std::vector<std::string> out;
  for (const auto& id : blocks) {
    const auto* b = schema.find(id);
    if (b == nullptr || b->kind == project::BlockKind::Group) return {};
    const auto t = project::target_name(id);
    bool any = false;
    for (const auto& name : {t, t + "_tests", t + "_integration"}) {
      if (!declared.contains(name)) continue;
      any = true;
      if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    }
    if (!any) return {};
  }
  return out;
}

std::string block_of_output(const project::Schema& schema, std::string_view output) {
  // The target: the folder of its objects, else the file's name without what the platform adds.
  std::string target;
  constexpr std::string_view kObjects = "CMakeFiles/";
  if (output.starts_with(kObjects)) {
    auto rest = output.substr(kObjects.size());
    target = std::string(rest.substr(0, std::min(rest.find(".dir/"), rest.size())));
  } else {
    auto slash = output.find_last_of("/\\");
    target = std::string(slash == std::string_view::npos ? output : output.substr(slash + 1));
    for (std::string_view ext : {".exe", ".a", ".lib"}) {
      if (target.ends_with(ext)) target.resize(target.size() - ext.size());
    }
    if (output.ends_with(".a") && target.starts_with("lib")) target.erase(0, 3);
  }
  std::string best;
  for (const auto& b : schema.blocks) {
    if (b.external()) continue;
    if (b.kind == project::BlockKind::Entry && target == schema.project.name) return b.id;
    const auto t = project::target_name(b.id);
    // "shared_types_tests" is of shared.types, not of the group shared: the longest name wins.
    if ((target == t || target.starts_with(t + "_")) && b.id.size() > best.size()) best = b.id;
  }
  return best;
}

}  // namespace kk::analysis
