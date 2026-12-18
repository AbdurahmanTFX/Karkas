// "Build and run" (docs/adr/0037): which program runs, the build that makes it, the programs a project
// with its own build may name.
#include <doctest/doctest.h>

#include "kk/agents/run.hpp"
#include "kk/agents/testing.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

core::Schema load(const test::TempDir& d) {
  auto s = core::load_schema(d.path());
  REQUIRE(s);
  return std::move(*s);
}

}  // namespace

namespace {
#ifdef _WIN32
const std::string kExe = ".exe";
std::vector<std::string> shell(const std::string& line) { return {"cmd.exe", "/d", "/s", "/c", line}; }
#else
const std::string kExe;
#endif
}  // namespace

TEST_CASE("run: the program of a generated project is its entry block's executable, run_command wins") {
  test::TempDir d{"run_gen"};
  test::write(d / "project.ksl", "@project tone\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose plays a tone\nkind entry\nthread main\n");
  core::Config cfg;
  auto t = agents::run_target(load(d), cfg);
  CHECK_FALSE(t.ok());
  CHECK(core::contains(t.error, "the entry block app has no code yet"));
  CHECK(core::contains(t.error, "run_command"));
  CHECK(t.generated.empty());

  test::write(d / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");
  t = agents::run_target(load(d), cfg, {"--freq", "440 Hz"});
  REQUIRE(t.ok());
  CHECK_FALSE(t.command);
  CHECK(t.generated == "build/tone" + kExe);
  CHECK(t.argv == std::vector<std::string>{(d.path() / ("build/tone" + kExe)).string(), "--freq", "440 Hz"});
  CHECK(t.shown == "build/tone" + kExe + " --freq '440 Hz'");

  cfg.build_dir = "out";
  CHECK(agents::run_target(load(d), cfg).shown == "out/tone" + kExe);

  cfg.run_command = "out/tone --loud";
  t = agents::run_target(load(d), cfg);
  REQUIRE(t.ok());
  CHECK(t.command);
#ifdef _WIN32
  CHECK(t.argv == shell("out\\tone --loud"));  // cmd.exe would run "out" with the switch /tone (ADR 0084)
#else
  CHECK(t.argv == std::vector<std::string>{"/bin/sh", "-c", "out/tone --loud", "sh"});
#endif
  CHECK(t.generated == "out/tone" + kExe);  // what the command replaced
  t = agents::run_target(load(d), cfg, {"a b"});
#ifdef _WIN32
  CHECK(t.argv == shell("out\\tone --loud \"a b\""));
#else
  CHECK(t.argv == std::vector<std::string>{"/bin/sh", "-c", "out/tone --loud \"$@\"", "sh", "a b"});
#endif
  CHECK(t.shown == "out/tone --loud 'a b'");
}

TEST_CASE("run: a project with its own build names its program, the build folder offers the programs it holds") {
  test::TempDir d{"run_own"};
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.cpp\n");
  test::write(d / "src/main.cpp", "#include <cstdio>\nint main() { std::puts(\"hello\"); }\n");
  test::write(d / "src/lib.cpp", "int answer() { return 42; }\n");
  test::write(d / "CMakeLists.txt",
              "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nadd_library(answer SHARED src/lib.cpp)\n"
              "add_executable(game src/main.cpp)\nset_target_properties(game PROPERTIES RUNTIME_OUTPUT_DIRECTORY bin)\n");
  const auto cmake = test::read(d / "CMakeLists.txt");
  core::Config cfg;
  auto t = agents::run_target(load(d), cfg);
  CHECK_FALSE(t.ok());
  CHECK(core::contains(t.error, "its own build"));
  CHECK(agents::program_candidates(d.path(), cfg).empty());  // nothing built yet

  agents::TestService svc(d.path(), cfg);
  std::string streamed;
  auto b = svc.build_program([&](std::string_view s) { streamed += s; });
  REQUIRE_MESSAGE(b, (b ? "" : b.error().message));
  CHECK_MESSAGE(b->ok, b->log);
  CHECK(core::contains(streamed, "Linking"));  // configure and build came through as they ran
  CHECK(test::read(d / "CMakeLists.txt") == cmake);  // never written

  auto c = agents::program_candidates(d.path(), cfg);
  CHECK(c == std::vector<std::string>{"build/bin/game" + kExe});  // no library, no CMake compiler checks
  auto help = agents::run_target_help(t, c);
  CHECK(core::contains(help, "  build/bin/game" + kExe + "\n"));
  CHECK(core::contains(help, "run_command = \"build/bin/game" + kExe + "\""));

  cfg.run_command = "build/bin/game";
  t = agents::run_target(load(d), cfg);
  CHECK(t.ok());
  CHECK(t.generated.empty());
}

TEST_CASE("run: the build of a project with a build command streams its output and keeps the errors") {
  test::TempDir d{"run_cmd"};
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  core::Config cfg;
#ifdef _WIN32
  cfg.build_command = "echo compiling&echo src/a.cpp:3:1: error: expected ;1>&2&exit 2";
#else
  cfg.build_command = "echo compiling; echo 'src/a.cpp:3:1: error: expected ;' 1>&2; exit 2";
#endif
  agents::TestService svc(d.path(), cfg);
  std::string streamed;
  int waited = 0;
  auto b = svc.build_program([&](std::string_view s) { streamed += s; }, [&] { ++waited; });
  REQUIRE(b);
  CHECK_FALSE(b->ok);
  CHECK(core::contains(streamed, "compiling"));
  CHECK(core::contains(b->summary, "src/a.cpp:3:1: error: expected ;"));
  CHECK(waited == 0);  // nobody else was building
  CHECK_FALSE(std::filesystem::exists(d / "CMakeLists.txt"));
}

TEST_CASE("run: words for a shell") {
  CHECK(agents::shell_quote("build/app") == "build/app");
  CHECK(agents::shell_quote("--gain=0.5") == "--gain=0.5");
  CHECK(agents::shell_quote("two words") == "'two words'");
  CHECK(agents::shell_quote("it's") == "'it'\\''s'");
  CHECK(agents::shell_quote("") == "''");
}

TEST_CASE("run: the one program of a project's own build becomes its program to run (ADR 0079)") {
  test::TempDir d{"run_adopt"};
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.cpp\n");
  test::write(d / "src/main.cpp", "int main() { return 0; }\n");
  test::write(d / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nadd_executable(game src/main.cpp)\n");
  test::write(d / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // A program as the build leaves it: an executable of this system.
  auto program = [&](const std::string& rel) {
#ifdef _WIN32
    test::write(d / rel, std::string("MZ program"));
#else
    test::write(d / rel, std::string("\x7f" "ELF program"));
    std::filesystem::permissions(d / rel, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
#endif
  };
  const std::string game = std::filesystem::path("build/bin/game" + kExe).make_preferred().string();
  core::Config cfg;
  auto none = agents::adopt_sole_program(load(d), cfg);
  REQUIRE(none);
  CHECK(none->empty());  // nothing built yet

  program("build/bin/game" + kExe);
  auto one = agents::adopt_sole_program(load(d), cfg);
  REQUIRE_MESSAGE(one, (one ? "" : one.error().message));
  CHECK(*one == game);
  CHECK(cfg.run_command == game);
  auto saved = core::load_config(d.path());
  REQUIRE(saved);
  CHECK(saved->run_command == game);  // the human sees it and can change it
  CHECK(agents::run_target(load(d), cfg).ok());

  // Named once: a second program does not replace it.
  program("build/bin/tool" + kExe);
  auto kept = agents::adopt_sole_program(load(d), cfg);
  REQUIRE(kept);
  CHECK(kept->empty());
  CHECK(cfg.run_command == game);

  // Two programs and nothing named: the human chooses from the list.
  core::Config fresh;
  auto two = agents::adopt_sole_program(load(d), fresh);
  REQUIRE(two);
  CHECK(two->empty());
  CHECK(fresh.run_command.empty());
}

TEST_CASE("run: a page is opened by the browser, by itself and when run_command names it (ADR 0090)") {
  test::TempDir d{"run_page"};
  test::write(d / "project.ksl", "@project pig\nlang html css javascript\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose the page\nkind entry\nthread main\n");
  core::Config cfg;
  auto t = agents::run_target(load(d), cfg);
  CHECK_FALSE(t.ok());  // no page yet
  CHECK(core::contains(t.error, "has none yet"));

  test::write(d / "blocks/app/index.html", "<!DOCTYPE html>\n<title>pig</title>\n");
  t = agents::run_target(load(d), cfg);
  REQUIRE_MESSAGE(t.ok(), t.error);
  CHECK(t.page == d.path() / "blocks/app/index.html");
  CHECK(t.shown == "blocks/app/index.html");
  CHECK(t.generated == "blocks/app/index.html");
  CHECK(t.argv.empty());
  CHECK_FALSE(t.command);

  // What the human named before: sh would say "Permission denied", exit code 126.
  cfg.run_command = " ./blocks/app/index.html ";
  t = agents::run_target(load(d), cfg);
  REQUIRE_MESSAGE(t.ok(), t.error);
  CHECK(t.command);
  CHECK(t.page == d.path() / "blocks/app/index.html");
  CHECK(t.argv.empty());

  // A command that only mentions a page stays a command.
  cfg.run_command = "firefox blocks/app/index.html";
  t = agents::run_target(load(d), cfg);
  CHECK(t.page.empty());
  CHECK_FALSE(t.argv.empty());
}

TEST_CASE("run: the entry file of a script language runs with its interpreter (ADR 0090)") {
  test::TempDir d{"run_script"};
  test::write(d / "project.ksl", "@project tool\nlang javascript\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose the program\nkind entry\nthread main\n");
  core::Config cfg;
  auto t = agents::run_target(load(d), cfg);
  CHECK_FALSE(t.ok());
  CHECK(core::contains(t.error, "has no code yet"));

  // One file: that one. More: the one with the name of an entry. Two without such a name: the human says it.
  CHECK(agents::entry_script({"blocks/app/start.js"}, "app") == "blocks/app/start.js");
  CHECK(agents::entry_script({"blocks/app/a.js", "blocks/app/main.js"}, "app") == "blocks/app/main.js");
  CHECK(agents::entry_script({"blocks/app/app.py", "blocks/app/b.py"}, "app") == "blocks/app/app.py");
  CHECK(agents::entry_script({"blocks/app/a.js", "blocks/app/b.js"}, "app").empty());
  CHECK(agents::entry_script({"blocks/app/style.css"}, "app").empty());

  test::write(d / "blocks/app/main.js", "console.log('hi');\n");
  test::write(d / "blocks/app/util.js", "\n");
  t = agents::run_target(load(d), cfg, {"a b"});
  if (core::find_installed("node").empty()) {
    CHECK(core::contains(t.error, "node, which is not installed"));
  } else {
    REQUIRE_MESSAGE(t.ok(), t.error);
    CHECK(t.generated == "blocks/app/main.js");
    CHECK(t.shown == "node blocks/app/main.js 'a b'");
    CHECK(t.argv == std::vector<std::string>{core::find_installed("node"), "blocks/app/main.js", "a b"});
    cfg.run_command = "blocks/app/util.js";  // a file that is no program
    t = agents::run_target(load(d), cfg);
    REQUIRE_MESSAGE(t.ok(), t.error);
    CHECK(t.argv == std::vector<std::string>{core::find_installed("node"), "blocks/app/util.js"});
    CHECK(t.command);
  }
}

TEST_CASE("run: of several built programs the one named like the project is its program (ADR 0090)") {
  test::TempDir d{"run_named"};
  test::write(d / "project.ksl", "@project my_game\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "CMakeLists.txt", "project(own CXX)\n");
  auto program = [&](const std::string& rel) {
#ifdef _WIN32
    test::write(d / rel, std::string("MZ program"));
#else
    test::write(d / rel, std::string("\x7f" "ELF program"));
    std::filesystem::permissions(d / rel, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
#endif
  };
  program("build/bin/level-editor" + kExe);
  program("build/bin/My-Game" + kExe);
  core::Config cfg;
  auto named = agents::adopt_sole_program(load(d), cfg);
  REQUIRE_MESSAGE(named, (named ? "" : named.error().message));
  CHECK(*named == std::filesystem::path("build/bin/My-Game" + kExe).make_preferred().string());

  // Two of that name (two build folders): the human chooses.
  program("build/release/my_game" + kExe);
  core::Config fresh;
  auto two = agents::adopt_sole_program(load(d), fresh);
  REQUIRE(two);
  CHECK(two->empty());
}
