// A folder that may not be read (another user's, a mounted one) ends no walk through a project (docs/adr/0099).
#include <doctest/doctest.h>

#include <filesystem>
#include <regex>
#include <string>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/project_files.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;

TEST_CASE("walks: every walk through folders steps over one it may not read, and none throws") {
  // `for (auto& e : recursive_directory_iterator(...))` throws in ++; without the option the walk is over at such a folder.
  static const std::regex begun(R"(recursive_directory_iterator(\s+\w+)?\(\s*[^)\s])");
  int walks = 0;
  for (const auto& e : fs::recursive_directory_iterator(KK_SOURCES)) {
    const auto name = e.path().generic_string();
    if (name.ends_with("/trial_freeze.cpp") || name.ends_with("/trial_copies.cpp")) continue;  // a part of the files would say something else: they fail
    if (!e.is_regular_file() || (!name.ends_with(".cpp") && !name.ends_with(".hpp")) || base::contains(name, "/tests/")) continue;
    const auto text = base::read_file(e.path());
    REQUIRE(text);
    for (std::sregex_iterator it(text->begin(), text->end(), begun), end; it != end; ++it) {
      const auto at = static_cast<std::size_t>(it->position());
      const auto before = text->substr(0, at), rest = text->substr(at, text->find(';', at) - at);
      const auto statement = before.substr(before.find_last_of("(;{") + 1);
      INFO(name << ":" << std::count(before.begin(), before.end(), '\n') + 1);
      CHECK(base::contains(rest, "skip_permission_denied"));
      CHECK_FALSE(statement.contains(" : "));
      ++walks;
    }
  }
  CHECK(walks > 30);
}

#ifndef _WIN32
TEST_CASE("walks: the files behind a folder that may not be read are found") {
  test::TempDir d{"walks"};
  for (const char* sub : {"a", "b", "c"}) fs::create_directories(d / sub / "inner");
  // Whatever the order of the folders is, one that is locked comes before the file.
  for (const char* file : {"a", "b", "c"}) {
    CAPTURE(file);
    test::write(d / file / "inner/x.cpp", "int x;\n");
    for (const char* sub : {"a", "b", "c"}) {
      if (std::string(sub) != file) fs::permissions(d / sub, fs::perms::none);
    }
    std::error_code ec;
    if (fs::directory_iterator(d / (std::string(file) == "a" ? "b" : "a"), ec); !ec) return;  // root reads everything
    CHECK(project::has_cpp(d.path()));
    for (const char* sub : {"a", "b", "c"}) fs::permissions(d / sub, fs::perms::owner_all);
    fs::remove(d / file / "inner/x.cpp");
  }
}
#endif
