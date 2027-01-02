// The kinds of build of every language, and the choice of one (builds.hpp, docs/adr/0129).
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>

#include "kk/base/text.hpp"
#include "kk/edit/builds.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

#ifdef _WIN32
const std::string kGradlew = "gradlew.bat", kRunsGradlew = ".\\gradlew ";
#else
const std::string kGradlew = "gradlew", kRunsGradlew = "./gradlew ";
#endif

struct Project {
  test::TempDir d{"builds"};
  test::Env config{"XDG_CONFIG_HOME", (d / "config").string()};
  std::filesystem::path root = d / "p";
  explicit Project(const std::string& card, const std::string& toml = "") {
    test::write(root / "project.ksl", card);
    if (!toml.empty()) test::write(root / "karkas.toml", toml);
  }
  [[nodiscard]] project::Config cfg() const { return *project::load_config(root); }
  [[nodiscard]] project::Project card() const { return project::load_schema(root)->project; }
  [[nodiscard]] std::string now() const { return edit::present_build(card(), cfg(), root); }
};

std::string id(const std::optional<edit::BuildKind>& k) { return k ? k->id : std::string("none"); }

}  // namespace

TEST_CASE("builds: every language Karkas knows has one, each with a name and a way to run its tests") {
  for (const auto& l : project::languages()) {
    const auto kinds = edit::build_kinds(l.id);
    REQUIRE_MESSAGE(!kinds.empty(), l.id);
    std::set<std::string> ids;
    for (const auto& k : kinds) {
      CHECK_MESSAGE(!k.name.empty(), l.id);
      CHECK_MESSAGE(ids.insert(k.id).second, l.id, " ", k.id);
    }
    CHECK_MESSAGE((l.id == "cpp" || !kinds.front().test.empty()), l.id);
    CHECK_MESSAGE(ids.contains("make"), l.id);  // everywhere
  }
  CHECK(edit::build_kinds("c++").front().id == "cmake");  // an alias is its language
  CHECK(edit::build_kinds("html").front().test == "node --test");
  CHECK(edit::build_kinds("auto").empty());
  CHECK(edit::build_kinds("klingon").empty());
}

TEST_CASE("builds: the files of a project say which one it has") {
  struct Case {
    std::string lang, file, text, id;
  };
  for (const auto& c : {Case{"cpp", "Makefile", "all:\n\tcc a.c\n", "make"}, Case{"cpp", "meson.build", "", "meson"}, Case{"cpp", "CMakeLists.txt", "", "cmake"},
                        Case{"java", "pom.xml", "", "maven"}, Case{"kotlin", "build.gradle.kts", "", "gradle"}, Case{"csharp", "Game.csproj", "", "dotnet"},
                        Case{"typescript", "pnpm-lock.yaml", "", "pnpm"}, Case{"javascript", "package.json", "{}", "npm"}, Case{"python", "uv.lock", "", "uv"},
                        Case{"dart", "pubspec.yaml", "name: a\n", "dart"}, Case{"dart", "pubspec.yaml", "dependencies:\n  flutter:\n    sdk: flutter\n", "flutter"},
                        Case{"ruby", "Gemfile", "", "bundler"}, Case{"haskell", "stack.yaml", "", "stack"}, Case{"go", "justfile", "test:\n  go test\n", "just"},
                        Case{"python", "main.py", "", "none"}, Case{"lua", "spec/sum_spec.lua", "", "busted"}, Case{"lua", "main.lua", "", "none"}, Case{"bash", "tests/sum.bats", "", "bats"}}) {
    test::TempDir d{"found"};
    test::write(d / c.file, c.text);
    CHECK_MESSAGE(id(edit::found_build(d.path(), c.lang)) == c.id, c.lang, " ", c.file);
  }
}

TEST_CASE("builds: a command is offered only for what the project has") {
  test::TempDir d{"fit"};
  test::write(d / "package.json", R"({"scripts": {"start": "node index.js"}})");
  const auto npm = *edit::found_build(d.path(), "javascript");
  CHECK(npm.build.empty());
  CHECK(npm.run == "npm start");
  CHECK(npm.test == "node --test");  // npm test would only say that there is no script
  test::write(d / "package.json", R"({"scripts": {"build": "tsc", "test": "vitest"}})");
  CHECK(edit::found_build(d.path(), "typescript")->build == "npm run build");
  CHECK(edit::found_build(d.path(), "typescript")->test == "npm test");
  test::write(d / "package.json", "no json");
  CHECK(edit::found_build(d.path(), "typescript")->test == "node --test");

  test::write(d / "c/Makefile", ".PHONY: all check\nall:\n\tcc a.c\ntest_dir := tests\ncheck: all\n\t./a\n");
  const auto make = *edit::found_build(d / "c", "cpp");
  CHECK(make.build == "make");
  CHECK(make.run.empty());
  CHECK(make.test == "make check");

  test::write(d / "j/build.gradle", "");
  CHECK(edit::found_build(d / "j", "java")->test == "gradle test");
  test::write(d / "j" / kGradlew, "");
  CHECK(edit::found_build(d / "j", "java")->test == kRunsGradlew + "test");
}

TEST_CASE("builds: a chosen one stands in the card and in the settings, and is what the project has then") {
  Project p("@project demo\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\nrule    a rule\n", "# a word of the user\n[project]\nlang = \"cpp\"\n");
  CHECK(p.now() == "cmake");
  REQUIRE(edit::choose_build(p.root, "cpp", "meson"));
  CHECK(p.now() == "meson");
  CHECK(p.card().build.value == "meson");
  CHECK(p.card().std.value == "c++20");
  CHECK(p.card().rules.size() == 1);
  CHECK(p.cfg().build_command == "meson setup build && meson compile -C build");
  CHECK(p.cfg().test_command == "meson test -C build");
  CHECK(base::contains(test::read(p.root / "karkas.toml"), "# a word of the user"));
  // Back: no command is left that would build it in another way.
  REQUIRE(edit::choose_build(p.root, "cpp", "cmake"));
  CHECK(p.now() == "cmake");
  CHECK(p.card().build.value == "cmake-ninja");
  CHECK(p.cfg().build_command.empty());
  CHECK(p.cfg().test_command.empty());
  CHECK_FALSE(edit::choose_build(p.root, "cpp", "cargo"));
  CHECK(p.now() == "cmake");
}

TEST_CASE("builds: the commands of the person stay, and are called their own") {
  Project p("@project demo\nlang    python\n", "[project]\nrun_command = \"python3 game.py\"\n[test]\ncommand = \"pytest\"\n");
  CHECK(p.now() == "pytest");  // how it is started belongs to no build
  REQUIRE(edit::choose_build(p.root, "python", "uv"));
  CHECK(p.now() == "uv");
  CHECK(p.cfg().run_command == "python3 game.py");
  REQUIRE(project::write_config_value(p.root, "test", "command", "pytest -x tests"));
  CHECK(p.now() == "own");
  REQUIRE(edit::choose_build(p.root, "python", "own"));
  CHECK(p.cfg().test_command == "pytest -x tests");
  CHECK(p.card().build.value == "own");
  CHECK(p.now() == "own");
  // One that came from the kind before goes with it.
  Project r("@project demo\nlang    rust\n", "[project]\nbuild_command = \"cargo build\"\nrun_command = \"cargo run\"\n[test]\ncommand = \"cargo test\"\n");
  CHECK(r.now() == "cargo");
  REQUIRE(edit::choose_build(r.root, "rust", "make"));
  CHECK(r.cfg().run_command == "make run");
}

TEST_CASE("builds: another language brings its own build, and takes what was of the one before") {
  Project p("@project demo\nidea    a game\nlang    cpp\nbuild   cmake-ninja\nstd     c++23\ntest    doctest\nrule    a rule\n");
  REQUIRE(edit::choose_languages(p.root, {"rust"}));
  CHECK(p.card().lang.value == "rust");
  CHECK(test::read(p.root / "project.ksl").ends_with("rule    a rule\n"));
  CHECK_FALSE(p.card().std.set);
  CHECK_FALSE(p.card().test.set);
  CHECK(p.card().idea.value == "a game");
  CHECK(p.cfg().lang == "rust");
  CHECK(p.now() == "cargo");
  CHECK(p.cfg().test_command == "cargo test");
  // Several: the first one is the main one. What lies in the folder decides.
  test::write(p.root / "yarn.lock", "");
  test::write(p.root / "package.json", R"({"scripts": {"test": "jest"}})");
  REQUIRE(edit::choose_languages(p.root, {"ts", "html", "css", "html"}));
  CHECK(p.card().lang.value == "typescript html css");
  CHECK(p.now() == "yarn");
  CHECK(p.cfg().test_command == "yarn test");
  CHECK(p.cfg().run_command.empty());
  REQUIRE(edit::choose_languages(p.root, {"cpp", "python"}));
  CHECK(p.card().std.value == "c++23");  // the one it had
  CHECK(p.card().test.value == "doctest");
  CHECK(p.now() == "cmake");
  CHECK(p.cfg().test_command.empty());
  REQUIRE(edit::choose_languages(p.root, {"auto"}));
  CHECK(p.card().lang.value == "auto");
  CHECK_FALSE(p.card().build.set);
  CHECK(p.now().empty());

  const auto before = test::read(p.root / "project.ksl");
  CHECK_FALSE(edit::choose_languages(p.root, {}));
  CHECK_FALSE(edit::choose_languages(p.root, {"klingon"}));
  CHECK_FALSE(edit::choose_languages(p.root, {"auto", "go"}));
  CHECK(test::read(p.root / "project.ksl") == before);
}

TEST_CASE("builds: commands of the person's own outlive another language") {
  Project p("@project demo\nlang    python\n", "[project]\nbuild_command = \"./tools/build.sh\"\n[test]\ncommand = \"./tools/test.sh\"\n");
  REQUIRE(edit::choose_languages(p.root, {"go"}));
  CHECK(p.card().lang.value == "go");
  CHECK(p.cfg().build_command == "./tools/build.sh");
  CHECK(p.cfg().test_command == "./tools/test.sh");
}

TEST_CASE("builds: a card that names a build without its commands has none yet") {
  Project p("@project demo\nlang    cpp\nbuild   make\nstd     c++23\ntest    doctest\n");
  CHECK(p.now().empty());
  REQUIRE(edit::choose_build(p.root, "cpp", "make"));
  CHECK(p.now() == "make");
  CHECK(p.cfg().build_command == "make");
}

TEST_CASE("builds: a language beside the main one changes nothing of the build") {
  Project p("@project demo\nlang    cpp\nbuild   cmake-ninja\nstd     c++23\ntest    doctest\n");
  REQUIRE(edit::choose_build(p.root, "cpp", "meson"));
  REQUIRE(edit::choose_languages(p.root, {"cpp", "python"}));
  CHECK(p.card().lang.value == "cpp python");
  CHECK(p.now() == "meson");
  CHECK(p.card().std.value == "c++23");
}

TEST_CASE("builds: a Makefile is the build only where it clearly builds the code") {
  struct Case {
    std::string lang, text, id;
  };
  for (const auto& c : {Case{"python", "test:\n\tpytest\nrun:\n\tpython3 main.py\n", "none"}, Case{"javascript", "all:\n\tnode x.js\n", "none"},
                        Case{"cpp", "docs:\n\tdoxygen\nclean:\n\trm -rf html\n", "none"}, Case{"cpp", "pages:\n\tdoxygen\n", "none"},
                        Case{"cpp", "CXX := g++\n$(APP): $(OBJ)\n\t$(CXX) -o $@ $^\n", "make"}, Case{"rust", "all:\n\trustc main.rs\n", "make"}}) {
    test::TempDir d{"makefile"};
    test::write(d / "Makefile", c.text);
    CHECK_MESSAGE(id(edit::found_build(d.path(), c.lang)) == c.id, c.lang, " ", c.text);
  }
}

TEST_CASE("builds: make builds, whatever target stands first") {
  struct Case {
    std::string text, build, test;
  };
  for (const auto& c : {Case{"clean:\n\trm -rf out\nbuild:\n\tcc a.c\n", "make build", ""}, Case{"run: all\n\t./a\nall:\n\tcc a.c\ncheck:\n\t./t\n", "make all", "make check"},
                        Case{"clean:\n\trm -rf out\n", "", ""}, Case{"clean:\n\techo test: all\n\techo build: x\n", "", ""}, Case{"# words: here\n.PHONY: clean\nNAME = a:b\n%.o: %.c\n\tcc $<\na.out: a.o\n\tcc $<\nclean:\n\trm a.out\n", "make", ""},
                        Case{"all:\n\tcc a.c\n", "make", ""}}) {
    test::TempDir d{"targets"};
    test::write(d / "Makefile", c.text);
    for (const auto& k : edit::build_kinds("cpp", d.path())) {
      if (k.id != "make") continue;
      CHECK_MESSAGE(k.build == c.build, c.text);
      CHECK_MESSAGE(k.test == c.test, c.text);
    }
    for (const auto& k : edit::build_kinds("python", d.path())) {  // pytest needs nothing of a Makefile
      if (k.id == "make") CHECK_MESSAGE(k.test == (c.test.empty() ? "pytest" : c.test), c.text);
    }
  }
}

TEST_CASE("builds: the test that npm writes into every new package.json is none") {
  test::TempDir d{"placeholder"};
  test::write(d / "package.json", R"({"scripts": {"test": "echo \"Error: no test specified\" && exit 1"}})");
  CHECK(edit::found_build(d.path(), "javascript")->test == "node --test");
}

TEST_CASE("builds: one chosen before its file was there is fitted to it, and is still that one") {
  Project p("@project demo\nlang    javascript\n");
  REQUIRE(edit::choose_build(p.root, "javascript", "npm"));
  CHECK(p.cfg().build_command == "npm run build");
  CHECK_FALSE(*edit::fit_build(p.root));  // no file yet, nothing to go by
  test::write(p.root / "package.json", R"({"scripts": {"start": "node index.js", "test": "node --test"}})");
  CHECK(p.now() == "npm");
  CHECK(*edit::fit_build(p.root));
  CHECK(p.cfg().build_command.empty());
  CHECK(p.cfg().run_command == "npm start");
  CHECK(p.cfg().test_command == "npm test");
  CHECK(p.now() == "npm");
  CHECK_FALSE(*edit::fit_build(p.root));
  // A script that comes later, and a build step the person took out: the card still says whose commands these are.
  test::write(p.root / "package.json", R"({"scripts": {"build": "tsc", "start": "node index.js", "test": "node --test"}})");
  CHECK(p.now() == "npm");
  CHECK_FALSE(*edit::fit_build(p.root));
  REQUIRE(edit::choose_languages(p.root, {"rust"}));
  CHECK(p.now() == "cargo");

  Project own("@project demo\nlang    cpp\nbuild   make\nstd     c++20\ntest    doctest\n", "[project]\nbuild_command = \"make -j4 game\"\n[test]\ncommand = \"make test\"\n");
  test::write(own.root / "Makefile", "all:\n\tc++ a.cpp\ntest:\n\t./t\n");
  CHECK_FALSE(*edit::fit_build(own.root));
  CHECK(own.cfg().build_command == "make -j4 game");
}

TEST_CASE("builds: a build of the language beside C++ leaves the C++ to CMake") {
  Project p("@project demo\nlang    python\n");
  test::write(p.root / "uv.lock", "");
  REQUIRE(edit::choose_languages(p.root, {"python", "cpp"}));
  CHECK(p.card().std.value == "c++20");
  REQUIRE(edit::choose_build(p.root, "python", "uv"));
  CHECK(p.cfg().build_command.empty());  // it would stand in the place of the build of the C++
  CHECK(p.cfg().test_command == "uv run pytest");
  CHECK(p.now() == "uv");
  REQUIRE(edit::choose_build(p.root, "python", "make"));
  CHECK(p.cfg().build_command == "make");  // it can build both

  test::TempDir d{"both"};
  const test::Env config{"XDG_CONFIG_HOME", (d / "config").string()};
  test::write(d / "p/uv.lock", "");
  REQUIRE(edit::init_project(d / "p", "x", edit::ProjectKind::Code, "python cpp", {.write_claude = false}));
  CHECK(project::load_config(d / "p")->build_command.empty());
  CHECK(project::load_schema(d / "p")->project.build.value == "cmake-ninja");
}

TEST_CASE("builds: what the person wrote beside the language is there again when C++ is") {
  const std::string card = "@project demo\nlang    cpp  # fast\nbuild   cmake-ninja  # as at work\nstd     c++17  # the customer wants 17\ntest    gtest\nrule    a rule\n";
  Project p(card);
  REQUIRE(edit::choose_languages(p.root, {"python"}));
  CHECK_FALSE(p.card().std.set);
  CHECK_FALSE(p.card().test.set);
  auto text = test::read(p.root / "project.ksl");
  CHECK_MESSAGE(base::contains(text, "lang    python  # fast\n"), text);
  REQUIRE(edit::choose_languages(p.root, {"go"}));
  REQUIRE(edit::choose_languages(p.root, {"cpp"}));
  CHECK(p.card().std.value == "c++17");
  CHECK(p.card().test.value == "gtest");
  text = test::read(p.root / "project.ksl");
  CHECK_MESSAGE(base::contains(text, "c++17  # the customer wants 17\n"), text);
  CHECK_MESSAGE(base::contains(text, "lang    cpp  # fast\n"), text);
  CHECK_MESSAGE(base::contains(text, "# as at work"), text);
  CHECK_FALSE_MESSAGE(base::contains(text, "# of C++"), text);

  Project windows("@project demo\r\nlang    cpp\r\nbuild   cmake-ninja\r\nstd     c++20\r\ntest    doctest\r\n");
  REQUIRE(edit::choose_build(windows.root, "cpp", "meson"));
  REQUIRE(edit::choose_languages(windows.root, {"rust"}));
  text = test::read(windows.root / "project.ksl");
  CHECK_MESSAGE(base::replace_all(text, "\r\n", "").find('\n') == std::string::npos, text);
  CHECK(windows.card().lang.value == "rust");
  // What stands around the changed lines is as it was.
  Project around("# mine\n\n@project demo\n   lang    python\nidea    a game\n");
  REQUIRE(edit::choose_build(around.root, "python", "uv"));
  CHECK(test::read(around.root / "project.ksl").starts_with("# mine\n\n@project demo\n   lang    python\n"));
}

TEST_CASE("builds: commands of the person's own are kept when a build is chosen, and come back") {
  const std::string settings = "[project]\nlang = \"cpp\"\nbuild_command = \"./tools/build.sh --fast\"  # do not touch\n\n[test]\ncommand = './t.sh \"a b\"'\n";
  Project p("@project demo\nlang    cpp\nbuild   own\nstd     c++20\ntest    doctest\n", settings);
  REQUIRE(edit::choose_build(p.root, "cpp", "make"));
  CHECK(p.now() == "make");
  CHECK(p.cfg().build_command == "make");
  REQUIRE(edit::choose_build(p.root, "cpp", "cmake"));  // another one between
  CHECK(p.cfg().build_command.empty());
  REQUIRE(edit::choose_build(p.root, "cpp", "own"));
  CHECK(p.cfg().build_command == "./tools/build.sh --fast");
  CHECK(p.cfg().test_command == "./t.sh \"a b\"");
  const auto text = test::read(p.root / "karkas.toml");
  CHECK_MESSAGE(base::contains(text, "# do not touch"), text);
  CHECK_FALSE_MESSAGE(base::contains(text, "# own:"), text);
  // Over several lines: as one.
  Project long_one("@project demo\nlang    python\n", "[test]\ncommand = \"\"\"\npytest\n\"\"\"\n");
  REQUIRE(edit::choose_build(long_one.root, "python", "uv"));
  CHECK(long_one.cfg().test_command == "uv run pytest");
  REQUIRE(edit::choose_build(long_one.root, "python", "own"));
  CHECK(base::trim(long_one.cfg().test_command) == "pytest");
}

TEST_CASE("builds: with another main language the card does not name the build of the one before") {
  Project p("@project demo\nlang    javascript\nbuild   npm\n", "[project]\nbuild_command = \"./b.sh\"\n[test]\ncommand = \"./t.sh\"\n");
  REQUIRE(edit::choose_languages(p.root, {"rust"}));
  CHECK(p.card().build.value == "own");
  CHECK(p.cfg().build_command == "./b.sh");
}

TEST_CASE("builds: a new project of any language has settings that can be read") {
  for (const auto& l : project::languages()) {
    test::TempDir d{"new"};
    const test::Env config{"XDG_CONFIG_HOME", (d / "config").string()};
    REQUIRE_MESSAGE(edit::init_project(d / "p", "x", edit::ProjectKind::Code, l.id, {.write_claude = false}), l.id);
    const auto cfg = project::load_config(d / "p");
    CHECK_MESSAGE(cfg, l.id, ": ", (cfg ? std::string() : cfg.error().str()));
  }
}

#ifndef _WIN32
TEST_CASE("builds: a new project is not tested with a program that is not here") {
  test::TempDir d{"absent"};
  const test::Env config{"XDG_CONFIG_HOME", (d / "config").string()}, home{"HOME", (d / "home").string()}, path{"PATH", (d / "bin").string()};
  const auto test_of = [&](const std::string& name, const std::string& lang) {
    REQUIRE(edit::init_project(d / name, "x", edit::ProjectKind::Code, lang, {.write_claude = false}));
    return project::load_config(d / name)->test_command;
  };
  CHECK(test_of("a", "bash").empty());
  CHECK(base::contains(test::read(d / "a/karkas.toml"), "bats tests"));  // named all the same
  CHECK(test_of("b", "rust") == "cargo test");                            // as it always was
  test::write(d / "bin/bats", "#!/bin/sh\n");
  std::filesystem::permissions(d / "bin/bats", std::filesystem::perms::owner_all);
  test::write(d / "c/tests/a.bats", "");
  CHECK(test_of("c", "bash") == "bats tests");
}
#endif

TEST_CASE("builds: a project that is brought in gets the build its files show (ADR 0129)") {
  struct Case {
    std::string code, file, text, kind, build, test;
  };
  for (const auto& c : {Case{"main.c", "Makefile", "all:\n\tcc main.c\ntest: all\n\t./a.out\n", "make", "make", "make test"},
                        Case{"src/Main.java", "pom.xml", "", "maven", "mvn -q compile", "mvn -q test"},
                        Case{"app.py", "poetry.lock", "name = \"pytest\"\n", "poetry", "poetry install", "poetry run pytest"}}) {
    test::TempDir d{"brought"};
    const test::Env config{"XDG_CONFIG_HOME", (d / "config").string()};
    const auto root = d / "p";
    test::write(root / c.code, "int main(void) { return 0; }\n");
    test::write(root / c.file, c.text);
    const auto program = c.build.substr(0, c.build.find(' '));
    for (const std::string end : {"", ".cmd"}) {
      test::write(d / "bin" / (program + end), "");
      std::filesystem::permissions(d / "bin" / (program + end), std::filesystem::perms::owner_all);
    }
    const test::Env here{"PATH", (d / "bin").string()};
    REQUIRE(edit::init_project(root, "", edit::ProjectKind::Auto, "", edit::InitOptions{.write_claude = false}));
    const auto cfg = project::load_config(root);
    REQUIRE(cfg);
    CHECK_MESSAGE(cfg->build_command == c.build, c.kind);
    CHECK_MESSAGE(cfg->test_command == c.test, c.kind);
    CHECK_MESSAGE(edit::present_build(project::load_schema(root)->project, *cfg, root) == c.kind, c.kind);
  }
  // One that has settings keeps them.
  test::TempDir d{"kept"};
  const test::Env config{"XDG_CONFIG_HOME", (d / "config").string()};
  test::write(d / "p/main.c", "int main(void) { return 0; }\n");
  test::write(d / "p/Makefile", "all:\n");
  test::write(d / "p/karkas.toml", "[project]\nbuild_command = \"./mk\"\n");
  REQUIRE(edit::init_project(d / "p", "", edit::ProjectKind::Auto, "", edit::InitOptions{.write_claude = false}));
  CHECK(project::load_config(d / "p")->build_command == "./mk");
}
