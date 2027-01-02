// Nothing the person wrote is lost or changed by a choice of build or language, and a new project waits for the file of its build
// (docs/adr/0129): what a second reader of builds.cpp could still break.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/edit/builds.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

const std::string kCpp = "@project demo\nlang    cpp\nbuild   own\nstd     c++20\ntest    doctest\n";
const std::string kOwn = "[project]\nlang = \"cpp\"\nbuild_command = \"./tools/build.sh --fast\"\n\n[test]\ncommand = \"./t.sh\"\n";

struct Project {
  test::TempDir d{"own"};
  test::Env config{"XDG_CONFIG_HOME", (d / "config").string()};
  std::filesystem::path root = d / "p";
  explicit Project(const std::string& card, const std::string& toml = "") {
    test::write(root / "project.ksl", card);
    if (!toml.empty()) test::write(root / "karkas.toml", toml);
  }
  [[nodiscard]] project::Config cfg() const { return *project::load_config(root); }
  [[nodiscard]] project::Project card() const { return project::load_schema(root)->project; }
  [[nodiscard]] std::string now() const { return edit::present_build(card(), cfg(), root); }
  [[nodiscard]] std::string toml() const { return test::read(root / "karkas.toml"); }
  [[nodiscard]] std::string word() const { return card().build.value; }
  void build(const std::string& lang, const std::string& kind) const {
    const auto r = edit::choose_build(root, lang, kind);
    REQUIRE_MESSAGE(r, kind, ": ", (r ? "" : r.error().str()));
  }
  void langs(const std::vector<std::string>& l) const {
    const auto r = edit::choose_languages(root, l);
    REQUIRE_MESSAGE(r, l.front(), ": ", (r ? "" : r.error().str()));
  }
  void command(const std::string& section, const std::string& key, const std::string& value) const { REQUIRE(project::write_config_value(root, section, key, value)); }
};

#ifndef _WIN32
// Only what lies in the folder `bin` is installed.
struct Installed {
  test::TempDir d{"installed"};
  test::Env config{"XDG_CONFIG_HOME", (d / "config").string()}, home{"HOME", (d / "home").string()}, path{"PATH", (d / "bin").string()};
  void add(const std::string& program) const {
    test::write(d / "bin" / program, "#!/bin/sh\n");
    std::filesystem::permissions(d / "bin" / program, std::filesystem::perms::owner_all);
  }
  std::filesystem::path made(const std::string& name, const std::string& lang) const {
    const auto r = edit::init_project(d / name, "x", edit::ProjectKind::Auto, lang, {.write_claude = false});
    REQUIRE_MESSAGE(r, name, ": ", (r ? "" : r.error().str()));
    return d / name;
  }
};
#endif

}  // namespace

TEST_CASE("own commands: one that is edited between two choices does not take the other one with it") {
  Project p(kCpp, kOwn);
  test::write(p.root / "Makefile", "all:\n\tcc a.c\ntest: all\n\t./a\n");
  p.build("cpp", "make");
  p.command("test", "command", "make test-fast");
  p.build("cpp", "meson");
  CHECK_MESSAGE(base::contains(p.toml(), "./t.sh"), p.toml());
  p.build("cpp", "own");
  CHECK(p.cfg().build_command == "./tools/build.sh --fast");
  CHECK(p.cfg().test_command == "make test-fast");            // the last one they wrote
  CHECK_MESSAGE(base::contains(p.toml(), "./t.sh"), p.toml());  // and the one before it is not gone
  CHECK(p.word() == "own");
  // Round and round: nothing piles up.
  for (int i = 0; i < 3; ++i) p.build("cpp", "make"), p.build("cpp", "own");
  const auto once = p.toml();
  p.build("cpp", "make"), p.build("cpp", "meson"), p.build("cpp", "own");
  CHECK(p.toml() == once);
}

TEST_CASE("own commands: those of each language come back with it") {
  Project p(kCpp, kOwn);
  p.build("cpp", "make");
  p.langs({"python"});
  p.command("test", "command", "pytest -q -x");
  p.build("python", "tox");
  p.langs({"cpp"});
  p.build("cpp", "own");
  CHECK(p.cfg().build_command == "./tools/build.sh --fast");
  CHECK(p.cfg().test_command == "./t.sh");
  p.build("cpp", "cmake");
  p.langs({"python"});
  p.build("python", "own");
  CHECK(p.cfg().test_command == "pytest -q -x");
  CHECK(p.cfg().build_command.empty());
}

TEST_CASE("own commands: an edited command of the language before does not keep its build in the next one") {
  Project py("@project demo\nlang    python\nbuild   pytest\n", "[test]\ncommand = \"pytest -q -x\"\n");
  py.langs({"cpp"});
  CHECK(py.word() == "cmake-ninja");  // Karkas builds it
  CHECK(py.cfg().test_command.empty());
  py.langs({"python"});
  py.build("python", "own");
  CHECK(py.cfg().test_command == "pytest -q -x");

  Project js("@project demo\nlang    javascript\nbuild   npm\n", "[project]\nbuild_command = \"npm run build\"\nrun_command = \"npm start\"\n[test]\ncommand = \"npm test -- --coverage\"\n");
  js.langs({"python"});
  CHECK(js.now() == "pytest");
  CHECK(js.cfg().build_command.empty());
  CHECK(js.cfg().run_command.empty());
  CHECK_MESSAGE(base::contains(js.toml(), "npm test -- --coverage"), js.toml());

  Project rs("@project demo\nlang    rust\n", "[project]\nbuild_command = \"cargo build\"\nrun_command = \"cargo run\"\n[test]\ncommand = \"cargo test --all\"\n");  // a new one names no build
  rs.langs({"python"});
  CHECK(rs.now() == "pytest");
  CHECK(rs.cfg().run_command.empty());
  rs.langs({"rust"});
  rs.build("rust", "own");
  CHECK(rs.cfg().build_command == "cargo build");
  CHECK(rs.cfg().run_command == "cargo run");
  CHECK(rs.cfg().test_command == "cargo test --all");

  // Scripts of their own belong to no language and stay, and C++ is built all the same.
  Project sh("@project demo\nlang    python\n", "[test]\ncommand = \"./t.sh\"\n");
  sh.langs({"cpp"});
  CHECK(sh.cfg().test_command == "./t.sh");
  CHECK(sh.word() == "cmake-ninja");
  // What was for another language is no answer for this one.
  Project other("@project demo\nlang    python\n", "[test]\ncommand = \"pytest -q -x\"\n");
  other.build("python", "unittest");
  other.langs({"cpp"});
  other.build("cpp", "make");
  other.build("cpp", "own");
  CHECK(other.cfg().build_command == "make");
  CHECK(other.cfg().test_command == "make test");
}

TEST_CASE("own commands: what came with a build goes when the own ones come back") {
  Project p(kCpp, "[project]\nbuild_command = \"./b.sh\"\n");
  p.build("cpp", "make");
  CHECK(p.cfg().test_command == "make test");
  CHECK(p.cfg().run_command == "make run");
  p.build("cpp", "own");
  CHECK(p.cfg().build_command == "./b.sh");
  CHECK(p.cfg().run_command.empty());
  CHECK(p.cfg().test_command.empty());
  // Theirs by their own word, though a build would say the same.
  Project same(kCpp, "[project]\nbuild_command = \"./b.sh\"\nrun_command = \"make run\"\n[test]\ncommand = \"make test\"\n");
  same.build("cpp", "make");
  same.build("cpp", "meson");
  same.build("cpp", "own");
  CHECK(same.cfg().run_command == "make run");
  CHECK(same.cfg().test_command == "make test");
}

TEST_CASE("own commands: C++ that CMake builds and a command of their own tests is built by CMake after every way around") {
  Project p("@project demo\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n", "[test]\ncommand = \"ctest --test-dir build -L fast\"  # the fast ones\n");
  CHECK(p.now() == "cmake");
  p.langs({"python"});
  CHECK(p.now() == "pytest");
  CHECK(p.cfg().test_command == "pytest");
  p.langs({"cpp"});
  CHECK(p.now() == "cmake");
  CHECK(p.word() == "cmake-ninja");
  p.build("cpp", "meson");
  p.build("cpp", "own");
  CHECK(p.cfg().test_command == "ctest --test-dir build -L fast");
  CHECK_MESSAGE(base::contains(p.toml(), "# the fast ones"), p.toml());
  CHECK(p.cfg().build_command.empty());
  CHECK(p.word() == "cmake-ninja");  // that is how it was built
  // Somebody else builds it: then it stays so.
  Project other(kCpp, "[test]\ncommand = \"./t.sh\"\n");
  other.build("cpp", "meson");
  other.build("cpp", "own");
  CHECK(other.word() == "own");
  CHECK(other.cfg().build_command.empty());
}

TEST_CASE("own commands: written in another way they are kept too, or nothing is changed at all") {
  Project quoted(kCpp, "[project]\n\"build_command\" = \"./b.sh\"\n[ test ]\n'command' = './t.sh'\n");
  quoted.build("cpp", "make");
  CHECK(quoted.cfg().build_command == "make");
  quoted.build("cpp", "own");
  CHECK(quoted.cfg().build_command == "./b.sh");
  CHECK(quoted.cfg().test_command == "./t.sh");

  for (const std::string toml : {"project.build_command = \"./b.sh\"\n", "test = { command = \"./t.sh\" }\n[project]\nbuild_command = \"./b.sh\"\n"}) {
    Project p(kCpp, toml);
    const auto r = edit::choose_build(p.root, "cpp", "make");
    REQUIRE_FALSE_MESSAGE(r, toml);
    CHECK_MESSAGE(base::contains(r.error().message, "karkas.toml"), r.error().message);
    CHECK(p.toml() == toml);
    CHECK(test::read(p.root / "project.ksl") == kCpp);
  }

  const std::string text = "[project]\nbuild_command = \"./b.sh\"\nidea = \"\"\"\n[test]\ncommand = 1\n\"\"\"\n[test]\ncommand = \"./t.sh\"\n";
  Project within(kCpp, text);
  within.build("cpp", "make");
  CHECK_MESSAGE(base::contains(within.toml(), "idea = \"\"\"\n[test]\ncommand = 1\n\"\"\"\n"), within.toml());
  within.build("cpp", "own");
  CHECK_MESSAGE(within.toml() == text, within.toml());

  Project broken(kCpp, kOwn);
  broken.build("cpp", "make");
  test::write(broken.root / "karkas.toml", base::replace_all(broken.toml(), "--fast\"", "--fast"));
  const auto card = test::read(broken.root / "project.ksl"), toml = broken.toml();
  CHECK_FALSE(edit::choose_build(broken.root, "cpp", "own"));
  CHECK(test::read(broken.root / "project.ksl") == card);
  CHECK(broken.toml() == toml);
}

TEST_CASE("own commands: the lines of C++ come back however they were set out") {
  Project p("@project demo\n  lang cpp\n  build cmake-ninja\n  std c++17\n\ttest\tgtest\n");
  p.langs({"python"});
  CHECK_FALSE(p.card().std.set);
  p.langs({"cpp"});
  CHECK(p.card().std.value == "c++17");
  CHECK(p.card().test.value == "gtest");
  CHECK_FALSE(base::contains(test::read(p.root / "project.ksl"), "# of C++"));
}

TEST_CASE("fit_build: a command somebody wrote is never changed, whatever the files say") {
  // The rules stand in a file the Makefile takes in.
  const std::string mine = "[project]\nbuild_command = \"make build\"\nrun_command = \"make run\"\n\n[test]\ncommand = \"make test\"  # mine\n";
  Project p("@project demo\nlang    cpp\nbuild   make\nstd     c++20\ntest    doctest\n", mine);
  test::write(p.root / "Makefile", "include mk/test.mk\nbuild:\n\tcc a.c\n");
  CHECK_FALSE(*edit::fit_build(p.root));
  CHECK(p.toml() == mine);
  // One chosen before its file was there gives way once, when the file can be read; what is written over it does not.
  Project npm("@project demo\nlang    javascript\n");
  npm.build("javascript", "npm");
  CHECK_MESSAGE(base::contains(npm.toml(), "package.json"), npm.toml());  // it says what it waits for
  test::write(npm.root / "package.json", "{\"scripts\": {\"build\": \"tsc\",}}");
  CHECK_FALSE(*edit::fit_build(npm.root));
  CHECK(npm.cfg().build_command == "npm run build");
  test::write(npm.root / "package.json", "{\"scripts\": {\"build\": \"tsc\"}}");
  CHECK(*edit::fit_build(npm.root));
  CHECK(npm.cfg().build_command == "npm run build");
  CHECK(npm.cfg().run_command.empty());
  CHECK(npm.cfg().test_command == "node --test");
  CHECK_FALSE_MESSAGE(base::contains(npm.toml(), "package.json"), npm.toml());
  npm.command("test", "command", "npm test");
  const auto settings = npm.toml();
  test::write(npm.root / "package.json", "{\"scripts\": {");  // in the middle of an edit
  CHECK_FALSE(*edit::fit_build(npm.root));
  CHECK(npm.toml() == settings);
  // Written over while it waited.
  Project over("@project demo\nlang    cpp\n");
  over.build("cpp", "make");
  over.command("project", "build_command", "make");
  over.command("test", "command", "make -j4 test");
  test::write(over.root / "Makefile", "install: build\nbuild:\n\tcc a.c\n");
  CHECK(*edit::fit_build(over.root));  // there is no rule to run it
  CHECK(over.cfg().build_command == "make");
  CHECK(over.cfg().run_command.empty());
  CHECK(over.cfg().test_command == "make -j4 test");
}

TEST_CASE("own commands: whatever is chosen in whatever order, no command and no line of the person is lost") {
  for (unsigned seed = 1; seed <= 40; ++seed) {
    std::mt19937 rng(seed);
    const auto any = [&](std::size_t n) { return static_cast<std::size_t>(rng() % n); };
    Project p("# the card of ours\n@project demo\nidea    a game\nlang    cpp\nbuild   cmake-ninja\nstd     c++17  # the customer\ntest    doctest\nrule    a rule\n", "# the settings of ours\n[project]\nlang = \"cpp\"\n\n[effort.blocks]\n  app = \"high\"  # it is hard\n");
    if (any(2) == 0) test::write(p.root / "Makefile", "clean:\n\trm x\nbuild:\n\tcc a.c\n");
    if (any(2) == 0) test::write(p.root / "package.json", any(2) == 0 ? "{}" : "{\"scripts\": {");
    std::set<std::string> theirs;
    std::string trail = std::to_string(seed) + ":";
    for (int step = 0; step < 30; ++step) {
      const auto lang = project::project_languages(p.card()).front()->id;
      if (const auto what = any(4); what == 0) {
        const bool tests = any(2) == 0;
        const auto now = tests ? p.cfg().test_command : p.cfg().build_command;
        theirs.erase(now);  // they write over it themselves
        const auto mine = "./mine-" + std::to_string(step) + ".sh";
        p.command(tests ? "test" : "project", tests ? "command" : "build_command", mine);
        theirs.insert(mine);
        trail += " " + mine;
      } else if (what == 1) {
        const auto to = std::vector<std::string>{"cpp", "python", "javascript", "java"}[any(4)];
        trail += " lang " + to;
        p.langs({to});
      } else if (what == 2) {
        trail += " own";
        p.build(lang, "own");
      } else {
        const auto kinds = edit::build_kinds(lang);
        const auto& k = kinds[any(kinds.size())].id;
        trail += " " + k;
        p.build(lang, k);
      }
      (void)*edit::fit_build(p.root);
      const auto toml = p.toml(), card = test::read(p.root / "project.ksl");
      for (const auto& c : theirs) REQUIRE_MESSAGE(base::contains(toml, "\"" + c + "\""), trail, "\n", c, "\n", toml);
      for (const char* line : {"# the settings of ours\n", "\n[effort.blocks]\n  app = \"high\"  # it is hard\n"}) REQUIRE_MESSAGE(base::contains(toml, line), trail, "\n", toml);
      for (const char* line : {"# the card of ours\n", "idea    a game\n", "c++17  # the customer\n", "rule    a rule\n"}) REQUIRE_MESSAGE(base::contains(card, line), trail, "\n", card);
    }
  }
}

TEST_CASE("makefile: a build that sends something out or starts the program is nobody's guess") {
  for (const std::string text : {"all: app upload\napp: a.cpp\n\tg++ a.cpp\nupload:\n\tscp app host:\n", "site: app upload\napp: a.cpp\n\tg++ a.cpp\nupload:\n\t@rsync -a app host:\n",
                                 "live: main.cpp\n\tg++ main.cpp && FAST=1 scp a.out host:\n", "build: app\napp: a.cpp\n\tg++ a.cpp\n\t@if true; then ./tools/deploy.sh; fi\n", "all: app\n\tgit push origin\napp: a.cpp\n\tg++ a.cpp\n",
                                 "all: app run\napp: a.cpp\n\tg++ a.cpp\nrun:\n\t./app\n", "all: a\na: b\n\tg++ b.cpp\nb:\n\tcurl -T x https://a.b\n", "all: app\n\t$(MAKE) upload\napp: a.cpp\n\tg++ a.cpp\n"}) {
    test::TempDir d{"sends"};
    test::write(d / "Makefile", text);
    CHECK_FALSE_MESSAGE(edit::found_build(d.path(), "cpp"), text);
  }
  for (const std::string text : {"all: lib app test\napp: a.cpp\n\tg++ --release a.cpp\nlib:\n\tar rcs l.a a.o\ntest: app\n\t./t\nupload:\n\tscp app host:\n", "all: app\n\t@echo done, now make upload\napp: a.cpp\n\tcurl -LO https://a.b/c.h\n\tg++ a.cpp\n\tinstall -d out\n"}) {
    test::TempDir d{"builds"};
    test::write(d / "Makefile", text);
    const auto k = edit::found_build(d.path(), "cpp");
    REQUIRE_MESSAGE(k, text);
    CHECK(k->build == "make");
  }
  // Many rules that need many: each is looked at once.
  std::string wide = "all: a0\n";
  for (int i = 0; i < 30; ++i) {
    for (int k = 0; k < 20; ++k) wide += "a" + std::to_string(i) + (k == 0 ? "" : "x" + std::to_string(k)) + ": a" + std::to_string(i + 1) + " a" + std::to_string(i + 1) + "x3 a" + std::to_string(i + 1) + "x7\n";
  }
  test::TempDir w{"wide"};
  test::write(w / "Makefile", wide + "a30:\n\tg++ a.cpp\n");
  CHECK(edit::found_build(w.path(), "cpp")->build == "make");
  // The same for its tests.
  test::TempDir d{"tests"};
  test::write(d / "Makefile", "all:\n\tg++ a.cpp\ntest: all\n\t./t\n\tscp log host:\n");
  CHECK(edit::found_build(d.path(), "cpp")->test.empty());
}

TEST_CASE("makefile: its first rule is the build only where it is seen to build") {
  struct Case {
    std::string text, build;
  };
  for (const auto& c : {Case{"deploy-site: game\n\tscp a.conf host:\ngame: a.o\n\tg++ a.o\n", ""}, Case{"docs-html:\n\tdoxygen\n\tg++ x.cpp\n", ""}, Case{"send: game\n\t@scp a.out host:\ngame: a.cpp\n\tg++ a.cpp\n", ""},
                        Case{"help:\n\t@echo see the README\ngame: a.cpp\n\tg++ a.cpp\n", ""}, Case{"game: a.cpp b.cpp\n\t@mkdir -p out && $(CXX) -o $@ $^\n", "make"}, Case{"$(BUILD)/$(APP): $(OBJS)\n\t$(CXX) -o $@ $^\n", "make"},
                        Case{"default: game\n\ngame: main.o\n\t$(LINK.cc) -o $@ $^\n", "make"}, Case{"game: main.o util.o\n", "make"}, Case{"default: page\npage:\n\tcp a b\n", ""}, Case{"CFLAGS += -O2\ngame: \\\n  a.cpp\n\t/usr/bin/clang++ a.cpp\n", "make"},
                        Case{"ready: build/app\nbuild/app:\n\tcmake -S . -B build\n\tcmake --build build\n", "make"}, Case{"a: b\nb: a\n", ""}, Case{".DEFAULT_GOAL := send\nsend:\n\tscp a b:\n", ""}, Case{"all:\n\t./mk.sh a.cpp\n", "make"}}) {
    test::TempDir d{"first"};
    test::write(d / "Makefile", c.text);
    const auto kinds = edit::build_kinds("cpp", d.path());
    CHECK_MESSAGE(std::ranges::find(kinds, std::string("make"), &edit::BuildKind::id)->build == c.build, c.text);
    CHECK_MESSAGE(edit::found_build(d.path(), "cpp").has_value() == !c.build.empty(), c.text);
  }
}

#ifndef _WIN32
TEST_CASE("new project: a build whose program is not here does not take the place of the usual tests") {
  Installed here;
  for (const auto& [name, lang, file, test] : {std::tuple("a", "python", "tox.ini", "pytest"), std::tuple("b", "python", "uv.lock", "pytest"), std::tuple("c", "python", "poetry.lock", "pytest"),
                                               std::tuple("d", "javascript", "bun.lockb", "node --test"), std::tuple("e", "javascript", "yarn.lock", "node --test")}) {
    test::write(here.d / name / file, "");
    const auto cfg = *project::load_config(here.made(name, lang));
    CHECK_MESSAGE(cfg.test_command == test, file);
    CHECK_MESSAGE(cfg.build_command.empty(), file);
  }
  for (const char* p : {"uv", "poetry", "npm", "yarn"}) here.add(p);
  // Its packages are not here: nothing it starts would be.
  test::write(here.d / "g/uv.lock", "[[package]]\nname = \"requests\"\n");
  CHECK(project::load_config(here.made("g", "python"))->test_command == "pytest");
  test::write(here.d / "h/poetry.lock", "[[package]]\nname = \"requests\"\n");
  CHECK(project::load_config(here.made("h", "python"))->test_command == "pytest");
  const std::string package = "{\"scripts\": {\"build\": \"vite build\", \"test\": \"vitest\"}, \"devDependencies\": {\"vite\": \"1\"}}";
  test::write(here.d / "i/package.json", package);
  CHECK(project::load_config(here.made("i", "javascript"))->test_command == "node --test");
  test::write(here.d / "j/package.json", package);
  test::write(here.d / "j/node_modules/vite/package.json", "{}");
  CHECK(project::load_config(here.made("j", "javascript"))->test_command == "npm test");
  test::write(here.d / "k/package.json", "{\"scripts\": {\"test\": \"node t.js\"}}");
  CHECK(project::load_config(here.made("k", "javascript"))->test_command == "npm test");
  test::write(here.d / "f/uv.lock", "[[package]]\nname = \"pytest\"\n");
  CHECK(project::load_config(here.made("f", "python"))->test_command == "uv run pytest");
}

TEST_CASE("new project: what its build needs comes with the code, and is set then") {
  Installed here;
  for (const char* p : {"gradle", "mvn", "dotnet", "dart", "cmake", "lua", "busted", "perl", "prove", "bats", "ruby", "rake", "php", "phpunit", "Rscript", "julia", "clojure"}) here.add(p);
  for (const char* lang : {"java", "kotlin", "csharp", "fsharp", "dart", "objc", "lua", "perl", "bash", "ruby", "php", "r", "julia", "clojure"}) {
    const auto root = here.made(lang, lang);
    const auto cfg = *project::load_config(root);
    CHECK_MESSAGE(cfg.build_command.empty(), lang);
    CHECK_MESSAGE(cfg.run_command.empty(), lang);  // the program of the entry block is started (ADR 0079)
    CHECK_MESSAGE(cfg.test_command.empty(), lang);
    CHECK_FALSE_MESSAGE(*edit::fit_build(root), lang);
  }
  test::write(here.d / "java/pom.xml", "");
  CHECK(*edit::fit_build(here.d / "java"));
  CHECK(project::load_config(here.d / "java")->test_command == "mvn -q test");
  CHECK(project::load_schema(here.d / "java")->project.build.value == "maven");
  CHECK_FALSE(*edit::fit_build(here.d / "java"));
  test::write(here.d / "bash/tests/sum.bats", "");
  CHECK(*edit::fit_build(here.d / "bash"));
  CHECK(project::load_config(here.d / "bash")->test_command == "bats tests");
  // Taken out again: that is an answer, too.
  REQUIRE(project::write_config_value(here.d / "bash", "test", "command", std::nullopt));
  CHECK_FALSE(*edit::fit_build(here.d / "bash"));
  // Somebody wrote their own before the file came.
  REQUIRE(project::write_config_value(here.d / "dart", "test", "command", std::string("./t.sh")));
  test::write(here.d / "dart/pubspec.yaml", "name: a\n");
  CHECK_FALSE(*edit::fit_build(here.d / "dart"));
  CHECK(project::load_config(here.d / "dart")->test_command == "./t.sh");
  // A project that is older than this asked for nothing.
  test::write(here.d / "old/project.ksl", "@project old\nlang    java\n");
  test::write(here.d / "old/pom.xml", "");
  CHECK_FALSE(*edit::fit_build(here.d / "old"));
  // With `lang auto` the code says the language, and its build may come later still.
  const auto later = here.made("later", "auto");
  test::write(later / "blocks/app/main.lua", "print(1)\n");
  REQUIRE(edit::settle_auto_lang(later));
  CHECK(project::load_config(later)->run_command.empty());
  CHECK(project::load_config(later)->test_command.empty());
  test::write(later / ".busted", "");
  CHECK(*edit::fit_build(later));
  CHECK(project::load_config(later)->test_command == "busted");
  // A file that is there is started.
  test::write(here.d / "one/main.lua", "print(1)\n");
  test::write(here.d / "one/.busted", "");
  CHECK(project::load_config(here.made("one", "lua"))->run_command == "lua main.lua");
}
#endif
