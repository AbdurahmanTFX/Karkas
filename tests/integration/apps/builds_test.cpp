// The builds one chooses on the page "Build, run and tests" (docs/adr/0129), for real: a small program of each language, built, started and tested
// with the commands its row puts into karkas.toml. What is not installed here is left out and named.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/cmake.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/builds.hpp"
#include "kk/project/model.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Trial {
  std::string lang, kind, tool;
  std::map<std::string, std::string> files;
  std::string code;                         // where the sum is counted
  std::pair<std::string, std::string> bug;  // what is changed in it so that its test fails
};

const std::string kSumHpp = "#pragma once\nint sum(int a, int b);\n";
const std::string kSumCpp = "#include \"sum.hpp\"\nint sum(int a, int b) { return a + b; }\n";
const std::string kMainCpp = "#include <iostream>\n#include \"sum.hpp\"\nint main() { std::cout << \"sum \" << sum(2, 2) << std::endl; }\n";
const std::string kTestCpp = "#include \"sum.hpp\"\nint main() { return sum(2, 2) == 4 ? 0 : 1; }\n";
const std::map<std::string, std::string> kCpp = {{"blocks/app/sum.hpp", kSumHpp}, {"blocks/app/sum.cpp", kSumCpp}, {"blocks/app/main.cpp", kMainCpp}, {"blocks/app/sum_test.cpp", kTestCpp}};

std::map<std::string, std::string> with(std::map<std::string, std::string> files, const std::string& path, const std::string& text) {
  files[path] = text;
  return files;
}

std::vector<Trial> trials() {
  const std::pair<std::string, std::string> minus = {"a + b", "a - b"};
  const std::map<std::string, std::string> js = {{"blocks/app/sum.js", "exports.sum = (a, b) => a + b;\n"},
                                                 {"blocks/app/main.js", "console.log('sum', require('./sum').sum(2, 2));\n"},
                                                 {"blocks/app/sum.test.js", "require('node:test')('sum', () => require('node:assert').equal(require('./sum').sum(2, 2), 4));\n"}};
  return {
      {"cpp", "meson", "meson",
       with(kCpp, "meson.build",
            "project('small', 'cpp')\nexecutable('small', 'blocks/app/main.cpp', 'blocks/app/sum.cpp')\n"
            "test('sum', executable('sum_test', 'blocks/app/sum_test.cpp', 'blocks/app/sum.cpp', build_by_default: false))\n"),
       "blocks/app/sum.cpp", minus},
      {"cpp", "make", "make",
       with(kCpp, "Makefile",
            "small: blocks/app/main.cpp blocks/app/sum.cpp\n\tc++ -o $@ $^\nsum_test: blocks/app/sum_test.cpp blocks/app/sum.cpp\n\tc++ -o $@ $^\n"
            "run: small\n\t@./small\ntest: sum_test\n\t./sum_test\n.PHONY: run test\n"),
       "blocks/app/sum.cpp", minus},
      {"rust", "cargo", "cargo",
       {{"Cargo.toml", "[package]\nname = \"small\"\nversion = \"0.1.0\"\nedition = \"2021\"\n\n[[bin]]\nname = \"small\"\npath = \"blocks/app/main.rs\"\n"},
        {"blocks/app/main.rs", "fn sum(a: i32, b: i32) -> i32 { a + b }\nfn main() { println!(\"sum {}\", sum(2, 2)); }\n#[test]\nfn two_and_two() { assert_eq!(sum(2, 2), 4); }\n"}},
       "blocks/app/main.rs", minus},
      {"go", "go", "go",
       {{"go.mod", "module small\n\ngo 1.21\n"},
        {"main.go", "package main\n\nimport \"fmt\"\n\nfunc sum(a, b int) int { return a + b }\n\nfunc main() { fmt.Println(\"sum\", sum(2, 2)) }\n"},
        {"main_test.go", "package main\n\nimport \"testing\"\n\nfunc TestSum(t *testing.T) {\n\tif sum(2, 2) != 4 {\n\t\tt.Fatal(\"no sum\")\n\t}\n}\n"}},
       "main.go", minus},
      {"javascript", "node", "node", with(js, "package.json", "{\"name\": \"small\", \"main\": \"blocks/app/main.js\"}\n"), "blocks/app/sum.js", minus},
      {"javascript", "npm", "npm",
       with(js, "package.json", "{\"name\": \"small\", \"scripts\": {\"start\": \"node blocks/app/main.js\", \"test\": \"node --test\"}}\n"), "blocks/app/sum.js", minus},
      {"python", "unittest", "python3",
       {{"blocks/app/main.py", "def sum_of(a, b):\n    return a + b\n\n\nif __name__ == '__main__':\n    print('sum', sum_of(2, 2))\n"},
        {"test_sum.py", "import sys, unittest\nsys.path.insert(0, 'blocks/app')\nsys.dont_write_bytecode = True\nfrom main import sum_of\n\n\n"
                        "class Sum(unittest.TestCase):\n    def test_sum(self):\n        self.assertEqual(sum_of(2, 2), 4)\n"}},
       "blocks/app/main.py", minus},
  };
}

void works(const std::string& lang, const std::string& kind) {
  const auto all = trials();
  const auto t = *std::ranges::find_if(all, [&](const Trial& x) { return x.lang == lang && x.kind == kind; });
  test::TempDir d("builds");
  if (base::find_installed(t.tool).empty()) {
    MESSAGE(t.tool << " is not installed here: " << t.lang << " with it is not tried");
    return;
  }
  const auto root = d / "p";
  test::write(root / "project.ksl", "@project small\nlang    " + t.lang + "\n");
  test::write(root / "blocks/app/block.ksl", "@block app\npurpose says what two and two are\nkind    entry\nthread  main\n");
  for (const auto& [path, text] : t.files) test::write(root / path, text);
  const auto chosen = edit::choose_build(root, t.lang, t.kind);
  REQUIRE_MESSAGE(chosen, (chosen ? std::string() : chosen.error().message));
  CAPTURE(test::read(root / "karkas.toml"));
  const auto karkas = [&](const std::string& word) {
    base::RunOptions o;
    o.argv = {KK_KARKAS, word};
    o.cwd = root;
    o.env = {{"HOME", (d / "home").string()}, {"XDG_CONFIG_HOME", (d / "home/config").string()}, {"XDG_CACHE_HOME", (d / "home/cache").string()}};
    const auto rustup = base::home_dir() / ".rustup";  // which compiler cargo takes stands there
    if (std::filesystem::exists(rustup) && std::getenv("RUSTUP_HOME") == nullptr) o.env["RUSTUP_HOME"] = rustup.string();
    o.timeout = std::chrono::seconds(300);
    const auto r = base::run(o);
    REQUIRE(r);
    return *r;
  };

  const auto ran = karkas("run");
  CHECK_MESSAGE(base::contains(ran.output, "sum 4"), ran.output);
  const auto good = karkas("test");
  CHECK_MESSAGE(good.exit_code == 0, good.output);
  test::write(root / t.code, base::replace_all(test::read(root / t.code), t.bug.first, t.bug.second));
  const auto bad = karkas("test");
  CHECK_MESSAGE(bad.exit_code != 0, bad.output);
  CHECK_FALSE_MESSAGE(std::filesystem::exists(root / "CMakeLists.txt"), "Karkas wrote a CMakeLists.txt");
}

}  // namespace

TEST_CASE("builds: what can build C++ beside a main language of its own is not built by CMake too, what cannot leaves it to CMake") {
  const auto of = [](const std::string& lang, const std::string& build) {
    project::Project p;
    p.lang.value = lang;
    p.build.value = build;
    p.lang.set = p.build.set = true;
    return analysis::built_by_cmake(p);
  };
  for (const auto& k : edit::build_kinds("cpp")) CHECK_MESSAGE(of("python cpp", k.id) == (k.id == edit::kCmakeKind), k.id);
  for (const char* other : {"pytest", "uv", "own", "cmake-ninja"}) CHECK_MESSAGE(of("python cpp", other), other);
  CHECK_FALSE(of("cpp python", "own"));
  CHECK_FALSE(of("c++", "meson"));
  CHECK(of("cpp", "cmake-ninja"));
}

TEST_CASE("builds: npm chosen before there is a package.json goes by it once it is there") {
  if (base::find_installed("node").empty() || base::find_installed("npm").empty()) return;
  test::TempDir d("later");
  test::write(d / "project.ksl", "@project small\nlang    javascript\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose says what two and two are\nkind    entry\nthread  main\n");
  REQUIRE(edit::choose_build(d.path(), "javascript", "npm"));
  test::write(d / "blocks/app/main.js", "console.log('sum', 4);\n");
  test::write(d / "blocks/app/app.test.js", "require('node:test')('sum', () => require('node:assert').equal(2 + 2, 4));\n");
  test::write(d / "package.json", "{\"name\": \"small\", \"scripts\": {\"start\": \"node blocks/app/main.js\", \"test\": \"node --test\"}}\n");
  base::RunOptions o;
  o.argv = {KK_KARKAS, "test"};
  o.cwd = d.path();
  o.env = {{"HOME", d.path().string()}};
  o.timeout = std::chrono::seconds(60);
  const auto r = base::run(o);
  REQUIRE(r);
  CHECK_MESSAGE(r->exit_code == 0, r->output);
  CHECK(test::read(d / "karkas.toml").find("npm run build") == std::string::npos);
}

// One case each: they run beside each other.
TEST_CASE("builds: C++ with Meson is built, started and tested with what was chosen (ADR 0129)") { works("cpp", "meson"); }
TEST_CASE("builds: C++ with Make is built, started and tested with what was chosen (ADR 0129)") { works("cpp", "make"); }
TEST_CASE("builds: Rust with Cargo is built, started and tested with what was chosen (ADR 0129)") { works("rust", "cargo"); }
TEST_CASE("builds: Go is built, started and tested with what was chosen (ADR 0129)") { works("go", "go"); }
TEST_CASE("builds: JavaScript with Node.js alone is built, started and tested with what was chosen (ADR 0129)") { works("javascript", "node"); }
TEST_CASE("builds: JavaScript with npm is built, started and tested with what was chosen (ADR 0129)") { works("javascript", "npm"); }
TEST_CASE("builds: Python with unittest is built, started and tested with what was chosen (ADR 0129)") { works("python", "unittest"); }
