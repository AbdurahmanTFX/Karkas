#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/drift.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

const project::Block* find(const edit::ImportPlan& p, std::string_view id) {
  for (const auto& b : p.blocks) {
    if (b.id == id) return &b;
  }
  return nullptr;
}

// Writes the planned cards the way an approved change would.
void write_cards(const std::filesystem::path& root, const edit::ImportPlan& plan) {
  for (const auto& b : plan.blocks) {
    test::write(root / "blocks" / project::id_to_rel_path(b.id) / "block.ksl", project::write_block(b));
  }
}

std::string diff_text(const edit::ImportPlan& plan) {
  std::string out;
  for (const auto& d : plan.diff) out += std::string(1, d.op) + " " + d.text + "\n";
  return out;
}

// A flat folder of 12 modules in two rings that call each other (graphics and sound), one call across.
void write_big_folder(const std::filesystem::path& root) {
  const std::vector<std::vector<std::string>> rings = {{"mesh", "shader", "texture", "camera", "light", "scene"},
                                                       {"mixer", "voice", "reverb", "sampler", "bus", "codec"}};
  for (const auto& ring : rings) {
    for (std::size_t i = 0; i < ring.size(); ++i) {
      const auto& m = ring[i];
      const auto& next = ring[(i + 1) % ring.size()];
      const auto& skip = ring[(i + 2) % ring.size()];
      test::write(root / "src/big" / (m + ".hpp"), "// " + m + " of the demo\n#pragma once\nint " + m + "_run(int x);\n");
      std::string cross = m == "mesh" ? "#include \"mixer.hpp\"\n" : "";
      std::string cross_call = m == "mesh" ? " + mixer_run(x)" : "";
      test::write(root / "src/big" / (m + ".cpp"), "#include \"" + m + ".hpp\"\n#include \"" + next + ".hpp\"\n#include \"" + skip +
                                                       ".hpp\"\n" + cross + "int " + m + "_run(int x) { return " + next + "_run(x) + " +
                                                       skip + "_run(x)" + cross_call + "; }\n");
    }
  }
}

}  // namespace

TEST_CASE("import: folders become groups, file pairs become leaves") {
  test::FixtureCopy p("legacy");
  auto plan = edit::plan_import(p.path(), {.whole = true});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  CHECK(plan->groups == 2);
  CHECK(plan->leaves == 6);
  CHECK(plan->skipped == std::vector<std::string>{"third_party"});
  CHECK(std::find(plan->files.begin(), plan->files.end(), "third_party/tiny/tiny.cpp") == plan->files.end());

  const auto* player = find(*plan, "game.player");
  REQUIRE(player != nullptr);
  CHECK(player->kind == project::BlockKind::Leaf);
  CHECK(player->file_list() == std::vector<std::string>{"src/game/hpp/player.hpp", "src/game/player.cpp"});
  CHECK(player->purpose.value == "The player: walks on walkable tiles and carries an inventory");
  REQUIRE(player->ports.size() == 3);  // public only: Update, Position, Bag
  CHECK(player->ports[0].signature() == "update(float, World)");
  CHECK(player->ports[1].signature() == "position() -> Vec2");
  REQUIRE(player->calls.size() == 1);
  CHECK(player->calls[0].target.str() == "game.world:is_walkable");
  REQUIRE(player->uses.size() == 2);  // types only: inventory, math
  CHECK(player->uses[0].target == "game.inventory");

  // Private methods (Clamp) are not ports; the first comment sentence is the purpose.
  const auto* camera = find(*plan, "util.camera");
  REQUIRE(camera != nullptr);
  CHECK(camera->purpose.value == "Camera wrapper: smooth follow and world bounds");
  CHECK(camera->ports.size() == 3);
  CHECK(std::none_of(camera->ports.begin(), camera->ports.end(), [](const project::Port& x) { return x.name == "clamp"; }));

  const auto* main = find(*plan, "game.main");
  REQUIRE(main != nullptr);
  CHECK(main->kind == project::BlockKind::Entry);
  CHECK(main->ports.empty());
  CHECK(main->calls.size() == 6);

  // A header with types only and no calls is shared; C files pair with their header.
  CHECK(find(*plan, "game.inventory")->kind == project::BlockKind::Shared);
  CHECK(find(*plan, "util.math")->file_list() == std::vector<std::string>{"src/util/math.c", "src/util/math.h"});
  CHECK(find(*plan, "util")->purpose.value == "src/util: camera, math");

  CHECK_MESSAGE(test::matches_golden("import/legacy.txt", edit::describe_plan(*plan) + "\n" + diff_text(*plan)),
                edit::describe_plan(*plan));
}

TEST_CASE("import: modules called builder or build_steps are cards like any other, build trees are not code") {
  // leveldb's db/builder.cc: its card was written to blocks/db/builder and never loaded (a folder starting
  // with "build" was taken for a build tree), so the import's own check reported E03 at once.
  test::TempDir d{"builder"};
  test::write(d / "project.ksl", "@project lv\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "db/builder.h", "#pragma once\nnamespace lv {\n// Writes a table.\nint BuildTable(int n);\n}\n");
  test::write(d / "db/builder.cc", "#include \"db/builder.h\"\nnamespace lv {\nint BuildTable(int n) { return n; }\n}\n");
  test::write(d / "db/build_steps.h", "#pragma once\nnamespace lv {\nint Steps();\n}\n");
  test::write(d / "db/build_steps.cc", "#include \"db/build_steps.h\"\nnamespace lv {\nint Steps() { return 2; }\n}\n");
  test::write(d / "db/db_impl.h", "#pragma once\nnamespace lv {\nint Open();\n}\n");
  test::write(d / "db/db_impl.cc",
              "#include \"db/db_impl.h\"\n#include \"db/builder.h\"\n#include \"db/build_steps.h\"\n"
              "namespace lv {\nint Open() { return BuildTable(1) + Steps(); }\n}\n");
  test::write(d / "main.cc", "#include \"db/db_impl.h\"\nint main() { return lv::Open(); }\n");
  test::write(d / "build-release/CMakeFiles/gen.cc", "int generated() { return 0; }\n");
  const test::ClosedFolder closed(d / "data");  // it ended the program (T-0043)
  auto plan = edit::plan_import(d.path(), {.whole = true});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  REQUIRE(find(*plan, "db.builder") != nullptr);
  REQUIRE(find(*plan, "db.build_steps") != nullptr);
  CHECK(std::none_of(plan->files.begin(), plan->files.end(), [](const std::string& f) { return f.starts_with("build-release/"); }));
  write_cards(d.path(), *plan);
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(s->blocks.size() == plan->blocks.size());
  CHECK(s->find("db.builder") != nullptr);
  CHECK(s->find("db.build_steps") != nullptr);
  auto issues = project::check_schema(*s);
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(std::none_of(issues.begin(), issues.end(), [](const project::Issue& i) { return i.severity == 'E'; }));
  auto drift = analysis::check_drift(*s);
  for (const auto& i : drift) MESSAGE(i.str());
  CHECK(std::none_of(drift.begin(), drift.end(), [](const project::Issue& i) { return i.code == "D06"; }));
}

TEST_CASE("import: test programs next to the code stay in the project's suite and are no orphans (ADR 0048)") {
  for (const char* f : {"db/c_test.c", "a/foo_unittest.cc", "foo-test.cpp", "foo.test.cpp", "test_foo.cpp", "tst_foo.cpp",
                        "FooTest.cpp", "src/test.cpp"}) {
    CHECK_MESSAGE(project::is_test_source(f), f);
  }
  for (const char* f : {"db/builder.cc", "latest.cpp", "contest.cpp", "util/testutil.cc", "foo_test.h", "attestation.cpp"}) {
    CHECK_FALSE_MESSAGE(project::is_test_source(f), f);
  }
  test::TempDir d{"tests"};
  test::write(d / "project.ksl", "@project calc\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "src/calc.h", "#pragma once\nint add(int a, int b);\n");
  test::write(d / "src/calc.cpp", "#include \"calc.h\"\nint add(int a, int b) { return a + b; }\n");
  test::write(d / "src/main.cpp", "#include \"calc.h\"\nint main() { return add(1, 2); }\n");
  // Sorted first and with its own main(): it took the entry away from main.cpp.
  test::write(d / "src/calc_test.cpp", "#include \"calc.h\"\nint main() { return add(2, 2) == 4 ? 0 : 1; }\n");
  test::write(d / "tests/more.cpp", "#include \"../src/calc.h\"\nint main() { return add(1, 1) == 2 ? 0 : 1; }\n");
  // A test helper with a header of its own is code with an api: it stays.
  test::write(d / "src/fixture_test.h", "#pragma once\nint fixture();\n");
  test::write(d / "src/fixture_test.cpp", "#include \"fixture_test.h\"\nint fixture() { return 1; }\n");
  auto plan = edit::plan_import(d.path(), {.whole = true});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  CHECK(plan->tests == std::vector<std::string>{"src/calc_test.cpp"});
  CHECK(plan->skipped == std::vector<std::string>{"tests"});
  CHECK(find(*plan, "calc_test") == nullptr);
  REQUIRE(find(*plan, "fixture_test") != nullptr);
  REQUIRE(find(*plan, "main") != nullptr);
  CHECK(find(*plan, "main")->kind == project::BlockKind::Entry);
  CHECK(base::contains(edit::describe_plan(*plan), "test programs left to the project's own suite: 1 (src/calc_test.cpp)"));
  write_cards(d.path(), *plan);
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  auto drift = analysis::check_drift(*s);
  for (const auto& i : drift) MESSAGE(i.str());
  CHECK(std::none_of(drift.begin(), drift.end(), [](const project::Issue& i) { return i.code == "D06"; }));
}

TEST_CASE("import: a lone source joins the header that declares its names with the same class (ADR 0048)") {
  // leveldb: util/cache_test.cc defines CacheTest::Insert, db/skiplist.h declares SkipList::Insert, and the
  // two became one block. A source defining SkipList<K>::Insert out of its class does belong to skiplist.h.
  test::TempDir d{"scope"};
  test::write(d / "project.ksl", "@project lv\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "db/skiplist.h",
              "#pragma once\nnamespace lv {\ntemplate <typename K>\nclass SkipList {\n public:\n  void Insert(const K& k);\n"
              "  bool Contains(const K& k) const;\n};\n}\n");
  test::write(d / "db/skiplist_impl.cc",
              "#include \"db/skiplist.h\"\nnamespace lv {\ntemplate <typename K>\nvoid SkipList<K>::Insert(const K& k) {}\n}\n");
  test::write(d / "util/cache_bench.cc",
              "namespace lv {\nclass CacheBench {\n public:\n  void Insert(int k) {}\n};\nint Run() { CacheBench b; b.Insert(1); return 0; }\n}\n");
  auto plan = edit::plan_import(d.path(), {.whole = true});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  const auto* skiplist = find(*plan, "db.skiplist");
  REQUIRE(skiplist != nullptr);
  CHECK(skiplist->file_list() == std::vector<std::string>{"db/skiplist.h", "db/skiplist_impl.cc"});
  const auto* bench = find(*plan, "util.cache_bench");
  REQUIRE(bench != nullptr);
  CHECK(bench->file_list() == std::vector<std::string>{"util/cache_bench.cc"});
}

TEST_CASE("import: what stands behind an export macro is public, and a name may begin like an operator (T-0012)") {
  test::TempDir d{"macros"};
  test::write(d / "project.ksl", "@project lib\nlang cpp\n");
  test::write(d / "src/lib.hpp", "#pragma once\n#define LIB_API\nstruct lib_stream;\nLIB_API lib_stream* lib_open(int n);\nLIB_API int operator_count(int n);\nclass LIB_API Ring {\n public:\n  int pop();\n};\n");
  test::write(d / "src/lib.cpp", "#include \"lib.hpp\"\nlib_stream* lib_open(int n) { return nullptr; }\nint operator_count(int n) { return n; }\nint Ring::pop() { return 1; }\n");
  auto plan = edit::plan_import(d.path(), {.whole = true});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  const auto* lib = find(*plan, "lib");
  REQUIRE_MESSAGE(lib != nullptr, diff_text(*plan));
  std::string ports;
  for (const auto& p : lib->ports) ports += p.name + " ";
  for (const std::string name : {"lib_open ", "operator_count ", "pop "}) CHECK_MESSAGE(base::contains(ports, name), ports);
}

TEST_CASE("import: a library without main() gets an empty entry, --exclude skips folders") {
  test::TempDir dir("imp");
  test::write(dir / "project.ksl", "@project lib\nidea    a library\n");
  test::write(dir / "include/lib/parser.hpp", "#pragma once\n// Parses the input.\nint parse(const char* text);\n");
  test::write(dir / "src/parser.cpp", "#include \"lib/parser.hpp\"\nint parse(const char* t) { return t ? 1 : 0; }\n");
  test::write(dir / "tools/gen.cpp", "int helper() { return 2; }\n");
  edit::ImportOptions opts;
  opts.whole = true;
  opts.exclude = {"tools"};
  auto plan = edit::plan_import(dir.path(), opts);
  REQUIRE(plan);
  // include/lib/parser.hpp + src/parser.cpp: one module found by the common stem.
  const auto* parser = find(*plan, "parser");
  REQUIRE(parser != nullptr);
  CHECK(parser->file_list() == std::vector<std::string>{"include/lib/parser.hpp", "src/parser.cpp"});
  CHECK(parser->purpose.value == "Parses the input");
  REQUIRE(find(*plan, "app") != nullptr);
  CHECK(find(*plan, "app")->kind == project::BlockKind::Entry);
  CHECK(plan->skipped == std::vector<std::string>{"tools"});
  CHECK(std::any_of(plan->warnings.begin(), plan->warnings.end(),
                    [](const std::string& w) { return base::contains(w, "no main()") && base::contains(w, "'app'"); }));
}

TEST_CASE("import: a big folder is cut into groups of modules that use each other (ADR 0060)") {
  test::FixtureCopy p("legacy");
  write_big_folder(p.path());
  auto plan = edit::plan_import(p.path(), {.whole = true});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  INFO(edit::describe_plan(*plan));
  REQUIRE(plan->clustered.size() == 1);
  CHECK(base::contains(plan->clustered[0], "big: 12 modules -> 2 groups"));
  std::string mesh_group, mixer_group;
  for (const auto& b : plan->blocks) {
    if (b.id.ends_with(".mesh")) mesh_group = project::parent_id(b.id);
    if (b.id.ends_with(".mixer")) mixer_group = project::parent_id(b.id);
  }
  CHECK(mesh_group.starts_with("big."));
  CHECK(mixer_group.starts_with("big."));
  CHECK(mesh_group != mixer_group);
  for (const auto& m : {"shader", "texture", "camera", "light", "scene"}) CHECK(find(*plan, mesh_group + "." + m) != nullptr);
  for (const auto& m : {"voice", "reverb", "sampler", "bus", "codec"}) CHECK(find(*plan, mixer_group + "." + m) != nullptr);
  CHECK(base::contains(edit::describe_plan(*plan), "big folders cut into groups"));

  // The imported schema with the new groups passes the checks.
  write_cards(p.path(), *plan);
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto issues = project::check_schema(*schema);
  CHECK_FALSE(project::has_errors(issues));

  // Off: the folder stays whole.
  test::FixtureCopy q("legacy");
  write_big_folder(q.path());
  edit::ImportOptions opts;
  opts.whole = true;
  opts.cluster = false;
  auto whole = edit::plan_import(q.path(), opts);
  REQUIRE(whole);
  CHECK(whole->clustered.empty());
  CHECK(find(*whole, "big.mesh") != nullptr);
}

TEST_CASE("import: an include is the file the project's build finds, where the names alone do not tell (ADR 0133)") {
  test::TempDir d{"built_import"};
  test::write(d / "project.ksl", "@project lib\nlang cpp\n");
  for (const char* area : {"old", "fresh"}) {
    const std::string a = area;
    test::write(d / (a + "/inc/conf.h"), "#pragma once\nint conf(int n);\n");
    test::write(d / (a + "/inc/conf.c"), "#include \"conf.h\"\nint conf(int n) { return n; }\n");
  }
  test::write(d / "app/pump.h", "#pragma once\nint pump(int n);\n");
  test::write(d / "app/pump.c", "#include \"pump.h\"\n#include \"conf.h\"\nint pump(int n) { return conf(n); }\n");
  const auto links = [&] {
    auto plan = edit::plan_import(d.path(), {.whole = true});
    REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
    const auto* pump = find(*plan, "app.pump");
    REQUIRE(pump != nullptr);
    std::string out;
    for (const auto& c : pump->calls) out += "call " + c.target.str() + "\n";
    for (const auto& u : pump->uses) out += "use " + u.target + "\n";
    return out;
  };
  const auto before = links();
  CHECK_FALSE(base::contains(before, "fresh"));  // two files have the name: nobody knows
  const auto root = d.path().generic_string();
  test::write(d / "build/compile_commands.json", "[{\"directory\": \"" + root + "/build\", \"file\": \"" + root + "/app/pump.c\", \"command\": \"cc -I../fresh/inc -I../old/inc -c ../app/pump.c\"}]");
  CHECK(base::contains(links(), "call fresh."));
  CHECK_FALSE(base::contains(links(), "old"));
  test::write(d / "build/compile_commands.json", "[{\"directory\": ");
  CHECK(links() == before);
}
