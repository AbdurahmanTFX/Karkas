// The build files of an imported project (docs/adr/0030): Karkas adds a block's new source file to the
// project's CMakeLists.txt, and a linker error names the block of its symbol.
#include <doctest/doctest.h>

#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/build_files.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// Endless Sky's layout: source/CMakeLists.txt lists one file per line, sorted, relative to source/.
const std::string kOnePerLine =
    "target_sources(EndlessSkyLib PRIVATE\n"
    "\tPlanet.cpp\n"
    "\tPlanet.h\n"
    "\tPlanetLabel.cpp\n"
    "\tPlanetLabel.h\n"
    "\tPlayerInfoPanel.cpp\n"
    "\tPlayerInfoPanel.h\n"
    ")\n";

}  // namespace

TEST_CASE("build files: a new source and header go into a one-per-line list, sorted, once") {
  test::TempDir d;
  test::write(d / "CMakeLists.txt", "project(es)\nadd_subdirectory(source)\n");
  test::write(d / "source/CMakeLists.txt", kOnePerLine);
  test::write(d / "source/PilotStatisticsPanel.cpp", "// panel\n");
  test::write(d / "source/PilotStatisticsPanel.h", "#pragma once\n");
  auto added = build::add_sources_to_build(
      d.path(), {"source/PlayerInfoPanel.cpp", "source/PilotStatisticsPanel.cpp", " source/PilotStatisticsPanel.h", "data/x.txt"});
  REQUIRE(added.size() == 1);
  CHECK(added[0] == "source/CMakeLists.txt: PilotStatisticsPanel.cpp, PilotStatisticsPanel.h");
  CHECK(test::read(d / "source/CMakeLists.txt") ==
        "target_sources(EndlessSkyLib PRIVATE\n"
        "\tPilotStatisticsPanel.cpp\n"
        "\tPilotStatisticsPanel.h\n"
        "\tPlanet.cpp\n"
        "\tPlanet.h\n"
        "\tPlanetLabel.cpp\n"
        "\tPlanetLabel.h\n"
        "\tPlayerInfoPanel.cpp\n"
        "\tPlayerInfoPanel.h\n"
        ")\n");
  // Named now: nothing more to add; the root list was never touched.
  CHECK(build::add_sources_to_build(d.path(), {"source/PilotStatisticsPanel.cpp", "source/PilotStatisticsPanel.h"}).empty());
  CHECK(test::read(d / "CMakeLists.txt") == "project(es)\nadd_subdirectory(source)\n");
}

TEST_CASE("build files: a file sorting last goes after the last one of its folder") {
  test::TempDir d;
  test::write(d / "source/CMakeLists.txt", kOnePerLine);
  test::write(d / "source/Ship.cpp", "\n");
  CHECK(build::add_sources_to_build(d.path(), {"source/Ship.cpp"}) ==
        std::vector<std::string>{"source/CMakeLists.txt: Ship.cpp"});
  CHECK(base::contains(test::read(d / "source/CMakeLists.txt"), "\tPlayerInfoPanel.h\n\tShip.cpp\n)\n"));
}

TEST_CASE("build files: files on one line of add_executable, paths from the root, headers only where headers are listed") {
  test::TempDir d;
  test::copy_tree(test::fixture("legacy"), d.path());
  test::write(d / "src/game/hud.cpp", "// hud\n");
  test::write(d / "src/game/hpp/hud.hpp", "#pragma once\n");
  auto added = build::add_sources_to_build(d.path(), {"src/game/hud.cpp", "src/game/hpp/hud.hpp"});
  REQUIRE(added.size() == 1);
  CHECK(added[0] == "CMakeLists.txt: src/game/hud.cpp");
  auto text = test::read(d / "CMakeLists.txt");
  CHECK_MESSAGE(base::contains(text, "add_executable(game src/game/hud.cpp src/game/main.cpp src/game/world.cpp"), text);
  CHECK_FALSE(base::contains(text, "hud.hpp"));
}

TEST_CASE("build files: a missing file, a folder no list names and a glob are left alone") {
  test::TempDir d;
  test::write(d / "CMakeLists.txt", "file(GLOB SRC src/*.cpp)\nadd_executable(app ${SRC})\n");
  test::write(d / "src/a.cpp", "\n");
  CHECK(build::add_sources_to_build(d.path(), {"src/a.cpp", "src/missing.cpp"}).empty());
  CHECK(test::read(d / "CMakeLists.txt") == "file(GLOB SRC src/*.cpp)\nadd_executable(app ${SRC})\n");
}

TEST_CASE("build files: the names of a linker error, most specific first") {
  using V = std::vector<std::string>;
  CHECK(build::link_error_names("/usr/bin/ld: <artificial>:(.text+0xa39e): undefined reference to "
                                 "`PilotStatisticsPanel::PilotStatisticsPanel(PlayerInfo&)'") ==
        V{"PilotStatisticsPanel", "PilotStatisticsPanel"});
  CHECK(build::link_error_names("a.o: multiple definition of `Twice(int)'; b.o: first defined here") == V{"Twice"});
  CHECK(build::link_error_names("ld.lld: error: undefined symbol: vtable for Panel") == V{"Panel"});
  CHECK(build::link_error_names("x.o: undefined reference to `ns::Map<int>::get() const'") == V{"ns", "Map"});
  CHECK(build::link_error_names("source/X.cpp:3:1: error: expected ';'").empty());
}

namespace {

using Lines = std::vector<std::string>;

// An imported program of two files and two blocks of Karkas beside it: the scene enters the house, the house asks the quests.
struct Beside {
  test::TempDir d{"beside"};
  explicit Beside(const std::string& cmake) {
    test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
    test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.cpp\ncall scene:draw\n");
    test::write(d / "blocks/scene/block.ksl", "@block scene\npurpose draws\nkind leaf\nthread main\nfiles src/scene.cpp src/scene.hpp\nfn draw() -> int\ncall house:enter\n");
    test::write(d / "src/main.cpp", "#include \"scene.hpp\"\nint main() { return draw(); }\n");
    test::write(d / "src/scene.hpp", "#pragma once\nint draw();\n");
    test::write(d / "src/scene.cpp", "#include \"scene.hpp\"\n#include \"house.hpp\"\nint draw() { return house::enter() - 1; }\n");
    block("house", "fn enter() -> int\ncall quests:next\n", "int enter();", "#include \"quests.hpp\"\nnamespace house {\nint enter() { return quests::next(); }\n}\n");
    block("quests", "fn next() -> int\n", "int next();", "namespace quests {\nint next() { return 1; }\n}\n");
    test::write(d / "CMakeLists.txt", cmake);
  }
  void block(const std::string& name, const std::string& links, const std::string& api, const std::string& impl) const {
    test::write(d / ("blocks/" + name + "/block.ksl"), "@block " + name + "\npurpose " + name + " of the game\nkind leaf\nthread any\n" + links);
    test::write(d / ("blocks/" + name + "/api/" + name + ".hpp"), "#pragma once\nnamespace " + name + " {\n" + api + "\n}\n");
    test::write(d / ("blocks/" + name + "/impl/" + name + ".cpp"), "#include \"" + name + ".hpp\"\n" + impl);
  }
  Lines add(const std::string& name) const { return build::add_sources_to_build(d.path(), {"blocks/" + name + "/impl/" + name + ".cpp"}); }
  [[nodiscard]] std::string cmake() const { return test::read(d / "CMakeLists.txt"); }
  // What stands in the list has to be right for CMake too.
  void builds() const {
    if (base::find_in_path("cmake") == "cmake" || base::find_in_path("ninja") == "ninja") return;
    for (const Lines& argv : {Lines{"cmake", "-S", ".", "-B", "build", "-G", "Ninja"}, Lines{"cmake", "--build", "build"}}) {
      base::RunOptions o;
      o.argv = argv;
      o.cwd = d.path();
      const auto r = base::run(o);
      REQUIRE(r);
      REQUIRE_MESSAGE(r->ok(), (r->output + "\n" + cmake()));
    }
  }
};

const std::string kHead = "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\n";

}  // namespace

TEST_CASE("build files: a block beside the imported code goes to the target of its callers, with what it uses (bugs.txt 43)") {
  Beside p(kHead + "add_executable(game  # the game\n    src/main.cpp\n    src/scene.cpp\n)  # its files\ntarget_compile_options(game PRIVATE -Wall)\n");
  CHECK((p.add("house") == Lines{"CMakeLists.txt: blocks/house/impl/house.cpp, blocks/house/api (headers), blocks/quests/api (headers), blocks/quests/impl/quests.cpp"}));
  CHECK_MESSAGE(p.cmake() == kHead +
                                 "add_executable(game  # the game\n    src/main.cpp\n    src/scene.cpp\n)  # its files\n\n# Blocks of Karkas (blocks/): it adds the new ones here.\n"
                                 "target_sources(game PRIVATE\n    blocks/house/impl/house.cpp\n    blocks/quests/impl/quests.cpp\n)\n"
                                 "target_include_directories(game PRIVATE\n    blocks/house/api\n    blocks/quests/api\n)\ntarget_compile_options(game PRIVATE -Wall)\n",
                p.cmake());
  p.builds();
  const auto text = p.cmake();
  CHECK(p.add("house").empty());
  CHECK(p.add("quests").empty());
  CHECK(p.cmake() == text);
  // The next one stands beside them, and so does its folder; one that only holds stubs waits.
  p.block("cat", "fn purr() -> int\n", "int purr();", "namespace cat {\nint purr() { return 3; }\n}\n");
  CHECK((p.add("cat") == Lines{"CMakeLists.txt: blocks/cat/impl/cat.cpp, blocks/cat/api (headers)"}));
  CHECK_MESSAGE(base::contains(p.cmake(), "target_sources(game PRIVATE\n    blocks/cat/impl/cat.cpp\n    blocks/house/impl/house.cpp\n"), p.cmake());
  CHECK(base::contains(p.cmake(), "PRIVATE\n    blocks/cat/api\n    blocks/house/api\n"));
  p.builds();
  p.block("dog", "fn bark() -> int\n", "int bark();", "// karkas:skeleton\nnamespace dog {\nint bark() { return 0; }\n}\n");
  CHECK(p.add("dog").empty());
}

TEST_CASE("build files: the target of a block is that of its callers, not every one there is (bugs.txt 43)") {
  SUBCASE("a library that the program and the tests link") {
    Beside p(kHead + "add_library(core STATIC src/scene.cpp)\ntarget_include_directories(core PUBLIC src)\nadd_executable(${PROJECT_NAME} src/main.cpp)\n"
                     "target_link_libraries(${PROJECT_NAME} PRIVATE core)\nadd_executable(core_tests src/main.cpp)\ntarget_link_libraries(core_tests core)\n");
    CHECK(p.add("house").size() == 1);
    CHECK_MESSAGE(base::contains(p.cmake(), "target_sources(core PRIVATE\n    blocks/house/impl/house.cpp\n    blocks/quests/impl/quests.cpp\n)"), p.cmake());
    CHECK(base::contains(p.cmake(), "target_include_directories(core PUBLIC\n    blocks/house/api\n"));
    CHECK_FALSE(base::contains(p.cmake(), "target_sources(${PROJECT_NAME}"));
    p.builds();
  }
  SUBCASE("two programs with the caller need it both") {
    Beside p(kHead + "add_executable(game src/main.cpp src/scene.cpp)\nadd_executable(game_tests src/main.cpp src/scene.cpp)\n");
    CHECK(p.add("house").size() == 1);
    CHECK(base::contains(p.cmake(), "target_sources(game PRIVATE"));
    CHECK(base::contains(p.cmake(), "target_sources(game_tests PRIVATE"));
    p.builds();
  }
  SUBCASE("nobody calls it: the program") {
    Beside p(kHead + "add_executable(game src/main.cpp src/scene.cpp)\nadd_executable(other src/main.cpp src/scene.cpp)\n");
    p.block("cat", "fn purr() -> int\n", "int purr();", "namespace cat {\nint purr() { return 3; }\n}\n");
    const auto text = p.cmake();
    CHECK(p.add("cat").empty());  // which of the two?
    CHECK(p.cmake() == text);
    test::write(p.d / "CMakeLists.txt", kHead + "add_executable(game src/main.cpp src/scene.cpp)\nadd_executable(game_tests src/main.cpp src/scene.cpp)\n");
    CHECK(p.add("cat").size() == 1);
    CHECK(base::contains(p.cmake(), "target_sources(game PRIVATE"));
    CHECK_FALSE(base::contains(p.cmake(), "target_sources(game_tests"));
  }
  SUBCASE("a list that another one includes speaks from the folder of that one") {
    Beside p(kHead + "include(cmake/game.cmake)\n");
    test::write(p.d / "cmake/game.cmake", "add_executable(game src/main.cpp src/scene.cpp)\n");
    CHECK((p.add("quests") == Lines{"cmake/game.cmake: blocks/quests/impl/quests.cpp, blocks/quests/api (headers)"}));
    CHECK(p.add("house").size() == 1);
    p.builds();
  }
  SUBCASE("a list in a folder, a target made in an if()") {
    Beside p(kHead + "add_subdirectory(src)\n");
    test::write(p.d / "src/CMakeLists.txt", "set(FILES main.cpp)\nlist(APPEND FILES scene.cpp)\nif(ANDROID)\n  add_library(game SHARED ${FILES})\nelse()\n  add_executable(game ${FILES})\nendif()\n"
                                            "if(WIN32)\n  message(STATUS w)\nendif()\n");
    CHECK((p.add("house") == Lines{"src/CMakeLists.txt: ../blocks/house/impl/house.cpp, ../blocks/house/api (headers), ../blocks/quests/api (headers), ../blocks/quests/impl/quests.cpp"}));
    const auto text = test::read(p.d / "src/CMakeLists.txt");
    CHECK_MESSAGE(base::contains(text, "endif()\n\n# Blocks of Karkas (blocks/): it adds the new ones here.\nif(TARGET game)\n  target_sources(game PRIVATE\n    ../blocks/house/impl/house.cpp\n"), text);
    CHECK_MESSAGE(base::contains(text, "  )\nendif()\nif(TARGET game)\n  target_include_directories(game P"), text);
    p.builds();
    CHECK(p.add("house").empty());
  }
}

TEST_CASE("build files: what a CMakeLists.txt takes by itself is not written into it again (bugs.txt 43)") {
  // The game of bugs.txt 32: its blocks by a glob, their api/ folders by a list of names.
  const std::string game = kHead +
                           "add_executable(game src/main.cpp src/scene.cpp)\nset(BLOCK_API_DIRS\n    blocks/house\n)\nforeach(dir IN LISTS BLOCK_API_DIRS)\n"
                           "    if (EXISTS ${CMAKE_SOURCE_DIR}/${dir}/api)\n        target_include_directories(game PRIVATE ${CMAKE_SOURCE_DIR}/${dir}/api)\n    endif()\nendforeach()\n"
                           "file(GLOB_RECURSE BLOCKS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/blocks/*.cpp)\nlist(FILTER BLOCKS INCLUDE REGEX \"/impl/\")\n"
                           "list(FILTER BLOCKS EXCLUDE REGEX \"/(tests|mocks)/\")\ntarget_sources(game PRIVATE ${BLOCKS})\n";
  Beside p(game);
  CHECK((p.add("house") == Lines{"CMakeLists.txt: blocks/quests/api (headers)"}));  // the one folder that is missing
  CHECK_FALSE(base::contains(p.cmake(), "blocks/house/impl"));
  p.builds();
  CHECK(p.add("house").empty());
  // A list only CMake can read to its end is left as it is.
  Beside q(kHead + "include(${SOMEWHERE}/files.cmake)\nadd_executable(game ${SRC})\nadd_executable(tool ${TOOL})\n");
  const auto text = q.cmake();
  CHECK(q.add("house").empty());
  CHECK(q.cmake() == text);
}
