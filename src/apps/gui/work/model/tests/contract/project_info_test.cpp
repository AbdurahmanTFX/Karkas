// What the project window shows of a project (ADR 0082): its card, and the commands of karkas.toml with what
// each one does when it is left empty.
#include <doctest/doctest.h>

#include <string>

#include "kk/base/paths.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"
#include "kk/gui/project_info.hpp"

using namespace kk::gui;

namespace {

void write(const std::filesystem::path& p, const std::string& text) {
  std::filesystem::create_directories(p.parent_path());
  REQUIRE(kk::base::write_file(p, text));
}

}  // namespace

TEST_CASE("project info: the card of a Python project and its commands (ADR 0082)") {
  kk::test::TempDir tmp;
  write(tmp.path() / "project.ksl", "@project snake\nidea    a snake game in the terminal\nlang    python\nrule    keep it small\n");
  const auto p = read_project_info(tmp.path());
  CHECK(p.error.empty());
  CHECK(p.name == "snake");
  CHECK(p.idea == "a snake game in the terminal");
  CHECK(p.lang == "python");
  REQUIRE(p.lang_names.size() == 1);
  CHECK(p.lang_names.front() == "Python");
  REQUIRE(p.rules.size() == 1);
  CHECK(p.rules.front() == "keep it small");
  CHECK_FALSE(p.cpp);
  CHECK_FALSE(p.auto_lang);

  kk::project::Config cfg;
  cfg.test_command = "pytest -q";
  const auto f = command_fields(p, cfg);
  REQUIRE(f.size() == 3);
  CHECK(f[0].section == "project");
  CHECK(f[0].key == "build_command");
  CHECK(f[0].value.empty());
  CHECK(f[0].when_empty == WhenEmpty::NothingToBuild);
  CHECK(f[1].key == "run_command");
  CHECK(f[1].when_empty == WhenEmpty::NoProgram);
  CHECK(f[1].example == "python3 main.py");  // the hint of init
  CHECK(f[2].section == "test");
  CHECK(f[2].key == "command");
  CHECK(f[2].value == "pytest -q");
  CHECK(f[2].example == "pytest");
  CHECK(f[2].when_empty == WhenEmpty::NoTests);
}

TEST_CASE("project info: C++ that Karkas builds, and C++ with its own CMakeLists.txt (ADR 0082)") {
  kk::test::TempDir tmp;
  write(tmp.path() / "project.ksl", "@project wav\nlang    cpp\nbuild   cmake-ninja\n");
  auto p = read_project_info(tmp.path());
  CHECK(p.cpp);
  CHECK_FALSE(p.own_cmake);
  kk::project::Config cfg;
  auto f = command_fields(p, cfg);
  REQUIRE(f.size() == 3);
  CHECK(f[0].when_empty == WhenEmpty::GeneratedBuild);
  CHECK(f[1].when_empty == WhenEmpty::EntryProgram);
  CHECK(f[2].when_empty == WhenEmpty::GeneratedTests);
  CHECK(f[0].example.empty());
  CHECK(p.build == "cmake");
  CHECK(p.missing.empty());  // Karkas writes it

  write(tmp.path() / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.25)\nproject(wav CXX)\n");
  p = read_project_info(tmp.path());
  CHECK(p.own_cmake);
  f = command_fields(p, cfg);
  CHECK(f[0].when_empty == WhenEmpty::OwnCmake);
  CHECK(f[1].when_empty == WhenEmpty::NoProgram);
  CHECK(f[2].when_empty == WhenEmpty::Ctest);
}

TEST_CASE("project info: imported C and C++ code without CMake is built by a command somebody has to name") {
  kk::test::TempDir tmp;
  write(tmp.path() / "project.ksl", "@project tool\nlang    cpp\n");
  write(tmp.path() / "blocks/app/block.ksl", "@block app\npurpose runs\nkind    entry\nthread  main\nfiles   src/main.c\n");
  write(tmp.path() / "src/main.c", "int main(void) { return 0; }\n");
  write(tmp.path() / "Makefile", "tool: src/main.c\n\tcc -o tool src/main.c\n");
  const auto p = read_project_info(tmp.path());
  CHECK(p.cpp);
  CHECK_FALSE(p.own_cmake);
  CHECK_FALSE(p.generated);
  const auto f = command_fields(p, kk::project::Config{});
  REQUIRE(f.size() == 3);
  CHECK(f[0].when_empty == WhenEmpty::NeedsCommand);
  CHECK(f[0].example == "make");
  CHECK(f[1].when_empty == WhenEmpty::NoProgram);
  CHECK(f[2].when_empty == WhenEmpty::NoTests);
}

TEST_CASE("project info: lang auto is settled by the code at the first build, and a missing card is said (ADR 0082)") {
  kk::test::TempDir tmp;
  write(tmp.path() / "project.ksl", "@project idea\nlang    auto\n");
  const auto p = read_project_info(tmp.path());
  CHECK(p.auto_lang);
  CHECK(p.lang_names.empty());
  for (const auto& f : command_fields(p, kk::project::Config{})) CHECK(f.when_empty == WhenEmpty::SettledFirst);

  kk::test::TempDir empty;
  CHECK_FALSE(read_project_info(empty.path()).error.empty());
}

TEST_CASE("project info: the kinds of build of the main language, and the one the project has (ADR 0129)") {
  kk::test::TempDir tmp;
  write(tmp.path() / "project.ksl", "@project shop\nlang    js html css\n");
  auto p = read_project_info(tmp.path());
  CHECK(p.langs == std::vector<std::string>{"javascript", "html", "css"});
  CHECK(p.build.empty());
  REQUIRE_FALSE(p.kinds.empty());
  CHECK(p.kinds.front().id == "node");
  write(tmp.path() / "karkas.toml", "[project]\nbuild_command = \"yarn run build\"\n[test]\ncommand = \"yarn test\"\n");
  p = read_project_info(tmp.path());
  CHECK(p.build == "yarn");
  CHECK(p.missing == "package.json");
  CHECK(command_fields(p, kk::project::Config{})[1].example == "yarn start");

  // C++ that Meson builds: no word of CMake.
  write(tmp.path() / "project.ksl", "@project wav\nlang    cpp\nbuild   meson\n");
  write(tmp.path() / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.25)\nproject(wav CXX)\n");
  write(tmp.path() / "karkas.toml", "[project]\nbuild_command = \"meson setup build && meson compile -C build\"\n[test]\ncommand = \"meson test -C build\"\n");
  p = read_project_info(tmp.path());
  CHECK(p.build == "meson");
  CHECK(p.missing == "meson.build");
  CHECK_FALSE(p.own_cmake);
  CHECK_FALSE(p.generated);
}
