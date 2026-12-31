#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/analysis/drift.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

// karkas import makes one card of all code, and one of each library of others (docs/adr/0124).
using namespace kk;

namespace {

struct Code {
  test::TempDir d{"box_import"};
  Code() { test::write(d / "project.ksl", "@project old\nlang    cpp\n"); }
  void file(const std::string& path, const std::string& text = "int x;\n") const { test::write(d / path, text); }
  [[nodiscard]] edit::ImportPlan plan(edit::ImportOptions o = {}) const {
    auto p = edit::plan_import(d.path(), o);
    REQUIRE_MESSAGE(p, (p ? "" : p.error().str()));
    return *p;
  }
  // id: its files line, a letter for the kind of box
  [[nodiscard]] std::string cards(const edit::ImportOptions& o = {}) const {
    std::string out;
    for (const auto& b : plan(o).blocks) {
      out += b.id + ":";
      for (const auto& f : b.files) {
        for (const auto& p : f.paths) out += " " + p;
      }
      out += b.box == project::Box::Open ? " open\n" : b.box == project::Box::Closed ? " closed\n" : "\n";
    }
    return out;
  }
};

const std::string kLicence = "Copyright somebody else. Do what you like.\n";

}  // namespace

TEST_CASE("import: all code is one box, the libraries of others are closed ones (ADR 0124)") {
  Code c;
  c.file("src/main.c", "int main(void) { return 0; }\n");
  c.file("src/deep/er.c");
  c.file("libs/SDL/LICENSE.txt", kLicence);
  c.file("libs/SDL/CMakeLists.txt", "project(SDL)\n");
  c.file("libs/SDL/src/window.c");
  c.file("libs/SDL/src/zlib/COPYING", kLicence);
  c.file("libs/SDL/src/zlib/Makefile", "all:\n");
  c.file("libs/SDL/src/zlib/z.c");
  c.file("libs/glad/glad.c");
  CHECK(c.cards() == "code: ./ open\nforeign:\nforeign.glad: libs/glad/ closed\nforeign.sdl: libs/SDL/ closed\n");
  const auto plan = c.plan();
  CHECK(plan.files == std::vector<std::string>{"src/deep/er.c", "src/main.c"});
  for (const auto& b : plan.blocks) test::write(c.d / "blocks" / project::id_to_rel_path(b.id) / "block.ksl", project::write_block(b));
  auto s = project::load_schema(c.d.path());
  REQUIRE(s);
  std::string said;
  for (const auto& i : project::check_schema(*s)) said += i.str() + "\n";
  for (const auto& i : analysis::check_drift(*s)) said += i.str() + "\n";
  CHECK(said == "");
  CHECK(c.plan().blocks.empty());  // nothing is left to import
  c.file("third_party/new/x.c");
  CHECK(c.cards() == "foreign.third_party: third_party/ closed\n");
}

TEST_CASE("import: what is a library of others (ADR 0124)") {
  Code c;
  c.file("lib/Makefile", "all:\n");
  c.file("lib/common/x.c");
  c.file("libs/own/x.c");
  CHECK(c.cards() == "code: ./ open\n");  // lib/ with a build of its own and no licence, libs/ where no neighbour has one
  c.file("vendor/a/x.c");
  c.file("node_modules/b/x.js");
  c.file("external/README", "none\n");
  CHECK(c.cards() == "code: ./ open\nforeign:\nforeign.vendor: vendor/ closed\n");
  c.file("LICENSE", "Copyright me.\n");
  c.file("packages/mine/LICENSE", "Copyright  me.");
  c.file("packages/mine/package.json", "{}\n");
  c.file("packages/mine/index.js", "export const a = 1;\n");
  c.file("tools/theirs/LICENCE.md", kLicence);
  c.file("tools/theirs/setup.py", "print(1)\n");
  c.file("a/b/c/d/LICENSE", kLicence);
  c.file("a/b/c/d/Makefile", "all:\n");
  c.file("a/b/c/d/x.c");
  c.file("other/LICENSE", kLicence);
  c.file("other/x.c");
  CHECK(c.cards() == "code: ./ open\nforeign:\nforeign.theirs: tools/theirs/ closed\nforeign.vendor: vendor/ closed\n");
}

TEST_CASE("import: two libraries of one name, a folder a person leaves out, code beside blocks (ADR 0124)") {
  Code c;
  c.file("x.c");
  for (const char* at : {"a/zlib", "b/zlib"}) {
    c.file(std::string(at) + "/COPYING", kLicence);
    c.file(std::string(at) + "/configure", "true\n");
    c.file(std::string(at) + "/z.c");
  }
  c.file("gen/out.c");
  c.file("blocks/foreign/block.ksl", "@block foreign\npurpose exists already\nkind group\n");
  c.file("blocks/foreign/x/block.ksl", "@block foreign.x\npurpose x\nkind leaf\nthread any\nfiles x.c\n");
  c.file("y.c");
  edit::ImportOptions o;
  o.exclude = {"gen/"};
  CHECK(c.cards(o) == "code: ./ open\nforeign.gen: gen/ closed\nforeign.zlib: a/zlib/ closed\nforeign.zlib_2: b/zlib/ closed\n");
  CHECK(c.plan(o).files == std::vector<std::string>{"y.c"});
}

TEST_CASE("import: a project without code has nothing to import, a single file is a box (ADR 0124)") {
  Code c;
  c.file("README.md", "read me\n");
  CHECK(c.plan().blocks.empty());
  c.file("game.c");
  CHECK(c.cards() == "code: ./ open\n");
  CHECK(edit::describe_plan(c.plan()).find("1 file") != std::string::npos);
}

TEST_CASE("import: many libraries of others are no crowded group (ADR 0124)") {
  Code c;
  c.file("x.c");
  for (int i = 0; i < 12; ++i) c.file("libs/lib" + std::to_string(i) + "/x.c");
  c.file("libs/lib3/LICENSE", kLicence);
  const auto plan = c.plan();
  CHECK(plan.blocks.size() == 14);  // the code, the group and twelve closed boxes
  for (const auto& b : plan.blocks) test::write(c.d / "blocks" / project::id_to_rel_path(b.id) / "block.ksl", project::write_block(b));
  auto s = project::load_schema(c.d.path());
  REQUIRE(s);
  CHECK(project::check_schema(*s).empty());
}

TEST_CASE("import: it names the code it leaves out, and why (ADR 0124)") {
  Code c;
  c.file("src/main.c", "int main(void) { return 0; }\n");
  c.file("src/build/plan.c");
  c.file("tests/main_test.c");
  const auto said = edit::describe_plan(c.plan());
  CHECK_MESSAGE(said.find("in no block:\n  src/build/  the name of a build folder\n  tests/  tests are in no block\n") != std::string::npos, said);
  for (int i = 0; i < 20; ++i) c.file("src/m" + std::to_string(i) + "/build/x.c");
  const auto many = edit::describe_plan(c.plan());
  CHECK_MESSAGE(many.find("  14 more\n") != std::string::npos, many);
}
