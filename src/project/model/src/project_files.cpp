#include "kk/project/project_files.hpp"

#include <filesystem>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <system_error>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::project {

bool is_code_file(const fs::path& p) { return language_of(p) != nullptr; }

bool is_build_dir_name(std::string_view name) {
  if (!name.starts_with("build")) return false;
  return name.size() == 5 || !(name[5] >= 'a' && name[5] <= 'z');
}

bool is_build_dir(const fs::path& dir) {
  std::error_code ec;
  return is_build_dir_name(dir.filename().string()) && !fs::exists(dir / "block.ksl", ec);
}

bool is_foreign_dir(std::string_view name) {
  static const std::set<std::string> names = {"third_party", "thirdparty", "3rdparty", "external", "extern",
                                              "vendor",      "deps",       "_deps",    "node_modules", "test",
                                              "tests",       "testing"};
  return names.contains(base::to_lower(name));
}

bool is_no_code_dir(const fs::path& dir) {
  static const std::set<std::string> names = {"node_modules", "_deps", "__pycache__", "vcpkg_installed", "test", "tests", "testing"};
  const auto name = dir.filename().string();
  std::error_code ec;
  return name.starts_with(".") || names.contains(base::to_lower(name)) || is_build_dir(dir) || fs::exists(dir / "pyvenv.cfg", ec) || fs::exists(dir / "project.ksl", ec);
}

bool is_test_source(const fs::path& p) {
  if (!is_code_file(p) || is_interface_file(p)) return false;
  const auto stem = p.stem().string();
  const auto low = base::to_lower(stem);
  if (low == "test" || low == "tests" || low == "unittest" || low == "unittests" || low == "conftest") return true;
  // Other languages (ADR 0051): foo_test.go, foo.spec.ts, foo_spec.rb, test-foo.sh.
  for (std::string_view s : {"_test", "_tests", "_unittest", "_unittests", "-test", "-tests", ".test", ".tests", ".spec", "_spec",
                             "-spec"}) {
    if (low.ends_with(s)) return true;
  }
  for (std::string_view s : {"test_", "tests_", "tst_", "test-"}) {
    if (low.starts_with(s)) return true;
  }
  // CamelCase: FooTest, FooTests (not "Latest" or "Contest": the T is a capital after a small letter).
  for (std::string_view s : {"Test", "Tests"}) {
    if (stem.size() > s.size() && stem.ends_with(s)) {
      char before = stem[stem.size() - s.size() - 1];
      if (before >= 'a' && before <= 'z') return true;
    }
  }
  return false;
}

Result<fs::path> find_project_root(const fs::path& start) {
  auto p = base::normalize(start);
  while (true) {
    if (std::error_code ec; fs::exists(p / "project.ksl", ec)) return p;
    if (!p.has_parent_path() || p.parent_path() == p) break;
    p = p.parent_path();
  }
  return fail("io", fmt::format("no project.ksl found in {} or its parents", start.string()));
}

fs::path karkas_cli(const fs::path& self) {
#ifdef _WIN32
  constexpr const char* kName = "karkas.exe";
#else
  constexpr const char* kName = "karkas";
#endif
  if (!self.empty()) {
    if (base::to_lower(self.stem().string()) == "karkas") return self;
    const auto dir = self.parent_path();
    for (const auto& cand : {dir / kName, dir.parent_path() / "cli" / kName}) {
      if (base::is_executable(cand)) return cand;
    }
  }
  const auto found = base::find_in_path("karkas");
  return found != "karkas" && base::is_executable(found) ? fs::path(found) : fs::path();
}

bool has_files(const fs::path& dir, std::string_view ext_set) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return false;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    // An exact extension of the set: a file without one (".gitkeep") is no source (".;" never matches).
    auto ext = it->path().extension().string();
    if (it->is_regular_file(ec) && !ext.empty() && base::contains(ext_set, ext + ";")) return true;
  }
  return false;
}

bool has_cpp(const fs::path& dir) { return has_files(dir, ".cpp;.cc;.cxx;"); }

}  // namespace kk::project
