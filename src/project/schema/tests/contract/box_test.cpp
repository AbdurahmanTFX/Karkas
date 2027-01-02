#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/box.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

// Code nobody has cut is one card, a box (docs/adr/0124).
using namespace kk;
using List = std::vector<std::string>;

namespace {

struct Old {
  test::TempDir d{"box"};
  Old() {
    test::write(d / "project.ksl", "@project old\nlang    cpp\n");
    test::write(d / "src/a.c", "int a(void) { return 1; }\n");
    test::write(d / "src/b.c", "int b(void) { return 2; }\n");
    card("code", "files ./\nbox open\n");
  }
  void card(const std::string& id, const std::string& lines) const {
    test::write(d / "blocks" / id / "block.ksl", "@block " + id + "\npurpose old code\nkind leaf\nthread any\n" + lines);
  }
  [[nodiscard]] project::Schema schema() const {
    auto s = project::load_schema(d.path());
    REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
    return *s;
  }
  [[nodiscard]] project::Block at(const std::string& id) const {
    const auto s = schema();
    REQUIRE(s.find(id) != nullptr);
    return *s.find(id);
  }
  [[nodiscard]] List inside(const std::string& id) const { return at(id).inside; }
  [[nodiscard]] List said(char severity) const {
    List out;
    for (const auto& i : project::check_schema(schema())) {
      if (i.severity == severity) out.push_back(i.code + " " + i.block);
    }
    return out;
  }
};

}  // namespace

TEST_CASE("box: it holds all code no other card has") {
  Old o;
  CHECK(o.inside("code") == List{"src/a.c", "src/b.c"});
  o.card("b", "files src/b.c\n");
  CHECK(o.inside("code") == List{"src/a.c"});
  CHECK(o.inside("b").empty());
  test::write(o.d / "tools/later.py", "print(1)\n");
  CHECK(o.inside("code") == List{"src/a.c", "tools/later.py"});
  CHECK(o.at("code").file_list() == List{"src/a.c", "tools/later.py"});
}

TEST_CASE("box: what a build makes, what others keep and what tests the program is not in it") {
  Old o;
  for (const char* f : {"build/x.c", "build-debug/x.c", ".git/x.c", "node_modules/x/x.js", "__pycache__/x.py", "venv/lib/x.py", "tests/x.c", "src/test/x.c", "src/a_test.c",
                        "blocks/code/x.c", "other/src/x.c"}) {
    test::write(o.d / f, "int x;\n");
  }
  test::write(o.d / "venv/pyvenv.cfg", "home = /usr\n");
  test::write(o.d / "other/project.ksl", "@project other\nlang cpp\n");
  test::write(o.d / "README.md", "read me\n");
  CHECK(o.inside("code") == List{"src/a.c", "src/b.c"});
}

TEST_CASE("box: of two boxes the inner one has the file") {
  Old o;
  test::write(o.d / "libs/SDL/src/window.c", "int w;\n");
  test::write(o.d / "libs/SDL2/x.c", "int x;\n");
  o.card("sdl", "files libs/SDL/\nbox closed\n");
  CHECK(o.inside("sdl") == List{"libs/SDL/src/window.c"});
  CHECK(o.inside("code") == List{"libs/SDL2/x.c", "src/a.c", "src/b.c"});
  CHECK(o.at("sdl").box == project::Box::Closed);
  o.card("other", "files libs/SDL/src/window.c\n");
  CHECK(o.inside("sdl").empty());
}

TEST_CASE("box: a link in the folder is followed nowhere") {
  Old o;
  test::TempDir far{"box_far"};
  test::write(far / "secret.c", "int s;\n");
  std::error_code ec;
  std::filesystem::create_directory_symlink(far.path(), o.d / "src/far", ec);
  std::filesystem::create_symlink(o.d / "src/a.c", o.d / "src/again.c", ec);
  CHECK(o.inside("code") == List{"src/a.c", "src/b.c"});
}

TEST_CASE("box: a schema with one needs no entry block and no guarantee") {
  Old o;
  CHECK(o.said('E').empty());
  CHECK(o.said('W').empty());
}

TEST_CASE("box: a folder is no list of files, a group is no box, one open box is enough") {
  Old o;
  o.card("part", "files src/\n");
  CHECK(o.said('E') == List{"E09 part"});
  o.card("part", "files src/a.c\n");
  test::write(o.d / "blocks/part/block.ksl", "@block part\npurpose a group\nkind group\nbox open\n");
  test::write(o.d / "blocks/part/leaf/block.ksl", "@block part.leaf\npurpose a leaf\nkind leaf\nthread any\nfiles src/a.c\n");
  CHECK(o.said('E') == List{"E08 part"});
  std::filesystem::remove_all(o.d / "blocks/part");
  o.card("more", "files src/\nbox open\n");
  CHECK(o.said('E').empty());
  CHECK(o.said('W') == List{"W17 more"});
  o.card("more", "box open\n");
  CHECK(o.said('E') == List{"E09 more"});
  o.card("more", "files gone/\nbox closed\n");
  CHECK(o.said('E').empty());
  CHECK(o.said('W') == List{"W07 more"});
}

TEST_CASE("box: git knows what is made and what somebody wrote") {
  Old o;
  const auto git = [&](std::vector<std::string> argv) {
    argv.insert(argv.begin(), "git");
    const auto r = base::run({.argv = std::move(argv), .cwd = o.d.path()});
    return r && r->ok();
  };
  if (!git({"init", "-q"})) return;  // no git here
  for (const char* f : {"src/build/plan.c", "buildSrc/Deps.kt", "build/made.c", "dist/app.js", "coverage/x.js", "src/deep/dist/y.js", "src/deep/z.c", "config.h", "out/kept.c", "tests/x.c", "other/src/x.c"}) {
    test::write(o.d / f, "int x;\n");
  }
  test::write(o.d / "other/project.ksl", "@project other\nlang cpp\n");
  test::write(o.d / ".gitignore", "dist/\n/coverage\nconfig.h\n");
  REQUIRE(git({"add", "src", "buildSrc", ".gitignore"}));
  CHECK(o.inside("code") == List{"buildSrc/Deps.kt", "out/kept.c", "src/a.c", "src/b.c", "src/build/plan.c", "src/deep/z.c"});
  REQUIRE(git({"config", "core.fsmonitor", "/nonexistent/hook"}));  // a word of git for its user, which is no name (T-0045)
  const auto s = o.schema();
  List why;
  for (const auto& l : project::left_out_of_boxes(s)) why.push_back(l.path + ": " + l.why);
  CAPTURE(base::join(why, "; "));
  CHECK(why == List{"build/: the name of a build folder, and git has no file of it", "config.h: git leaves it out", "coverage/: git leaves it out", "dist/: git leaves it out",
                    "other/: a project of its own", "src/deep/dist/: git leaves it out", "tests/: tests are in no block"});
  CHECK(project::why_outside(s, "src/deep/dist/y.js") == "src/deep/dist/ is left out: git leaves it out");
  CHECK(project::why_outside(s, "src/a.c").empty());
  CHECK(project::why_outside(s, "nowhere.c").empty());
}

TEST_CASE("box: without git the names of the folders tell what is made") {
  Old o;
  for (const char* f : {"src/build/plan.c", "dist/app.js", "node_modules/x/x.js", "src/a_test.c", "build-x/README.txt"}) test::write(o.d / f, "int x;\n");
  CHECK(o.inside("code") == List{"dist/app.js", "src/a.c", "src/b.c"});
  const auto s = o.schema();
  List why;
  for (const auto& l : project::left_out_of_boxes(s)) why.push_back(l.path + ": " + l.why);
  CAPTURE(base::join(why, "; "));
  CHECK(why == List{"src/a_test.c: tests are in no block", "src/build/: the name of a build folder"});
}

TEST_CASE("box: pieces cut out of one code may call each other in a circle") {
  Old o;
  o.card("a", "files src/a.c\nborder wanted\nfn a() -> int\ncall b:b\n");
  o.card("b", "files src/b.c\nborder none \"a window\"\nfn b() -> int\ncall a:a\n");
  CHECK(o.said('W').empty());
  o.card("b", "files src/b.c\nfn b() -> int\ncall a:a\n");
  CHECK(o.said('W') == List{"W05 a"});
}
