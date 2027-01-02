#include <doctest/doctest.h>

#include <algorithm>
#include <map>

#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// Builds a small project in a temp dir. Keys are block ids, values are card bodies
// without the "@block" header; the entry block "app" is added unless present.
struct Proj {
  kk::test::TempDir dir{"val"};
  explicit Proj(std::map<std::string, std::string> cards, bool add_entry = true) {
    kk::test::write(dir / "project.ksl", "@project t\nidea    test\n");
    if (add_entry && !cards.contains("app")) cards["app"] = "purpose entry point\nkind entry\nthread main\n";
    for (const auto& [id, body] : cards) {
      auto rel = project::id_to_rel_path(id);
      kk::test::write(dir.path() / "blocks" / rel / "block.ksl", "@block " + id + "\n" + body);
    }
  }
  project::Schema schema() {
    auto s = project::load_schema(dir.path());
    REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
    return *s;
  }
  std::vector<project::Issue> issues() { return project::check_schema(schema()); }
};

std::vector<project::Issue> with_code(const std::vector<project::Issue>& all, std::string_view code) {
  std::vector<project::Issue> out;
  std::copy_if(all.begin(), all.end(), std::back_inserter(out), [&](const project::Issue& i) { return i.code == code; });
  return out;
}

const char* kLeaf = "purpose p\nkind leaf\nthread main\ninv ok\n";

}  // namespace

TEST_CASE("validate: wavkit fixture has no errors and no warnings") {
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  auto issues = project::check_schema(*s);
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(issues.empty());
  CHECK(s->blocks.size() == 17);
  CHECK(s->find("stream.ring")->parent == "stream");
  CHECK(s->find("stream.ring")->depth == 2);
  CHECK(s->find("stream")->children == std::vector<std::string>{"stream.pump", "stream.ring"});
}

TEST_CASE("validate: E01 id does not match the folder") {
  kk::test::TempDir d{"e01"};
  kk::test::write(d / "project.ksl", "@project t\n");
  kk::test::write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind entry\n");
  kk::test::write(d / "blocks/io/block.ksl", "@block input\npurpose p\nkind group\n");
  kk::test::write(d / "blocks/io/r/block.ksl", "@block io.r\npurpose p\nkind leaf\ninv x\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  auto e = with_code(project::check_schema(*s), "E01");
  REQUIRE(e.size() == 1);
  CHECK(e[0].str() == "blocks/io/block.ksl:1:8: E E01 io: id 'input' does not match folder path, expected 'io'");
}

TEST_CASE("validate: E01 folder with blocks but without block.ksl") {
  kk::test::TempDir d{"e01b"};
  kk::test::write(d / "project.ksl", "@project t\n");
  kk::test::write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind entry\n");
  kk::test::write(d / "blocks/dsp/gain/block.ksl", "@block dsp.gain\npurpose p\nkind leaf\ninv x\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  auto e = with_code(project::check_schema(*s), "E01");
  REQUIRE(e.size() == 1);
  CHECK(e[0].message == "folder 'blocks/dsp' holds blocks but has no block.ksl");
}

TEST_CASE("validate: a folder among the blocks that cannot be read is said, the others are there (T-0043)") {
  kk::test::TempDir d{"closed"};
  kk::test::write(d / "project.ksl", "@project t\n");
  kk::test::write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind entry\n");
  const kk::test::ClosedFolder closed(d / "blocks/dsp"), inner(d / "blocks/group/inner");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(s->find("app") != nullptr);
  if (!closed.works()) return;
  auto e = with_code(project::check_schema(*s), "io");
  REQUIRE(e.size() == 2);
  CHECK(e[0].severity == 'W');
  CHECK(e[0].message.starts_with("folder 'blocks/dsp' cannot be read: "));
  CHECK(e[1].message.starts_with("folder 'blocks/group/inner' cannot be read: "));
}

TEST_CASE("validate: the folder of all blocks that cannot be read is an error, not a project without blocks (T-0043)") {
  kk::test::TempDir d{"closed_blocks"};
  kk::test::write(d / "project.ksl", "@project t\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(with_code(project::check_schema(*s), "io").empty());  // there is none yet
  const kk::test::ClosedFolder closed(d / "blocks");
  if (!closed.works()) return;
  s = project::load_schema(d.path());
  REQUIRE(s);
  auto e = with_code(project::check_schema(*s), "io");
  REQUIRE(e.size() == 1);
  CHECK(e[0].severity == 'E');
  CHECK(e[0].message.starts_with("folder 'blocks' cannot be read: "));
}

TEST_CASE("validate: E02 missing purpose or kind") {
  Proj p({{"a", "kind leaf\ninv x\n"}, {"b", "purpose p\n"}});
  auto e = with_code(p.issues(), "E02");
  REQUIRE(e.size() == 2);
  CHECK(e[0].block == "a");
  CHECK(e[0].message == "missing purpose");
  CHECK(e[1].block == "b");
  CHECK(e[1].message == "missing kind");
}

TEST_CASE("validate: E03 unknown block, unknown port, wrong use target") {
  Proj p({{"a", std::string(kLeaf) + "in x T from=nope:y\nin z T from=b:missing\ncall b:nofn\nuse b\n"},
          {"b", std::string(kLeaf) + "out y T\n"}});
  auto e = with_code(p.issues(), "E03");
  REQUIRE(e.size() == 4);
  CHECK(e[0].str() == "blocks/a/block.ksl:6:1: E E03 a: from= refers to unknown block 'nope'");
  CHECK(e[1].message == "block 'b' has no port 'missing'");
  CHECK(e[2].message == "block 'b' has no port 'nofn'");
  CHECK(e[3].message == "use target 'b' is a leaf block, not shared");
}

TEST_CASE("validate: E04 data link must come from an out port") {
  Proj p({{"a", std::string(kLeaf) + "in x T from=b:y\n"}, {"b", std::string(kLeaf) + "in y T\n"}});
  auto e = with_code(p.issues(), "E04");
  REQUIRE(e.size() == 1);
  CHECK(e[0].message == "data link needs an out port, but b:y is 'in'");
  CHECK(e[0].loc.line == 6);
}

TEST_CASE("validate: E05 call must target a fn") {
  Proj p({{"a", std::string(kLeaf) + "call b:y\n"}, {"b", std::string(kLeaf) + "out y T\n"}});
  auto e = with_code(p.issues(), "E05");
  REQUIRE(e.size() == 1);
  CHECK(e[0].message == "call target b:y is 'out', not fn");
}

TEST_CASE("validate: E06 tree shape and exactly one entry") {
  Proj p({{"g", "purpose p\nkind group\n"},
          {"l", std::string(kLeaf)},
          {"l.child", std::string(kLeaf)},
          {"app2", "purpose second entry\nkind entry\n"}});
  auto e = with_code(p.issues(), "E06");
  REQUIRE(e.size() == 3);
  std::vector<std::string> msgs;
  for (const auto& i : e) msgs.push_back(i.message);
  CHECK(std::find(msgs.begin(), msgs.end(), "group has no children") != msgs.end());
  CHECK(std::find(msgs.begin(), msgs.end(), "leaf block must not have children (found l.child)") != msgs.end());
  CHECK(std::find(msgs.begin(), msgs.end(), "project must have exactly one entry block, found 2") != msgs.end());
}

TEST_CASE("validate: E07 duplicate port names") {
  Proj p({{"a", std::string(kLeaf) + "out x T\nfn x() -> void\n"}});
  auto e = with_code(p.issues(), "E07");
  REQUIRE(e.size() == 1);
  CHECK(e[0].str() == "blocks/a/block.ksl:7:1: E E07 a: duplicate port name 'x'");
}

TEST_CASE("validate: a group comes from no shop, its blocks do (ADR 0096)") {
  Proj p({{"data", "purpose data\nkind group\norigin shop:cache@1\n"}, {"data.cache", std::string(kLeaf) + "origin shop:cache@1\n"}});
  const auto e = with_code(p.issues(), "E08");
  REQUIRE(e.size() == 1);
  CHECK(e[0].str() == "blocks/data/block.ksl:4:1: E E08 data: 'origin' is not allowed in a group block");
  Proj start({{"app", "purpose starts it\nkind entry\norigin shop:cache@1\n"}});
  CHECK(with_code(start.issues(), "E08").size() == 1);
}

TEST_CASE("validate: E08 directive not allowed for the block kind") {
  Proj p({{"g", "purpose p\nkind group\nthread main\n"},
          {"g.l", std::string(kLeaf)},
          {"app", "purpose p\nkind entry\nfn run() -> void\ninv x\n"}});
  auto e = with_code(p.issues(), "E08");
  REQUIRE(e.size() == 3);
  CHECK(e[0].str() == "blocks/app/block.ksl:4:1: E E08 app: 'fn' is not allowed in a entry block");
  CHECK(e[1].message == "'inv' is not allowed in a entry block");
  CHECK(e[2].message == "'thread' is not allowed in a group block");
}

TEST_CASE("validate: W01 thread crossing without via=") {
  Proj p({{"a", std::string(kLeaf) + "in x T from=b:y\nin z T from=b:w via=queue\n"},
          {"b", "purpose p\nkind leaf\nthread reader\ninv ok\nout y T\nout w T\n"},
          {"c", "purpose p\nkind leaf\nthread any\ninv ok\nin q T from=b:y\n"}});
  auto w = with_code(p.issues(), "W01");
  REQUIRE(w.size() == 1);
  CHECK(w[0].severity == 'W');
  CHECK(w[0].message == "data link b -> a crosses threads reader -> main without via=");
}

TEST_CASE("validate: W02 shared mutable state") {
  Proj p({{"a", std::string(kLeaf) + "state counter int with=b via=atomic\n"}, {"b", std::string(kLeaf)}});
  auto w = with_code(p.issues(), "W02");
  REQUIRE(w.size() == 1);
  CHECK(w[0].message == "shared mutable state 'counter' with b (risk)");
}

TEST_CASE("validate: W03 too many children and too deep") {
  std::map<std::string, std::string> cards{{"g", "purpose p\nkind group\n"}};
  for (int i = 0; i < 10; ++i) cards["g.c" + std::to_string(i)] = kLeaf;
  cards["d1"] = "purpose p\nkind group\n";
  cards["d1.d2"] = "purpose p\nkind group\n";
  cards["d1.d2.d3"] = "purpose p\nkind group\n";
  cards["d1.d2.d3.d4"] = "purpose p\nkind group\n";
  cards["d1.d2.d3.d4.d5"] = "purpose p\nkind group\n";
  cards["d1.d2.d3.d4.d5.d6"] = kLeaf;
  Proj p(cards);
  auto w = with_code(p.issues(), "W03");
  REQUIRE(w.size() == 2);
  CHECK(w[0].message == "depth 6 is more than 5");
  CHECK(w[1].message == "group has 10 children (more than 9)");
}

TEST_CASE("validate: W04 a long purpose, the word 'and' is no fault (ADR 0123)") {
  Proj p({{"a", "purpose keeps the habits and the days\nkind leaf\nthread main\ninv x\n"},
          {"b", "purpose " + std::string(101, 'x') + "\nkind leaf\nthread main\ninv x\n"}});
  auto w = with_code(p.issues(), "W04");
  REQUIRE(w.size() == 1);
  CHECK(w[0].message == "purpose is 101 characters long (more than 100)");
}

TEST_CASE("validate: W05 call cycle between leaves") {
  Proj p({{"a", std::string(kLeaf) + "fn f() -> void\ncall b:g\n"},
          {"b", std::string(kLeaf) + "fn g() -> void\ncall a:f\n"}});
  auto w = with_code(p.issues(), "W05");
  REQUIRE(w.size() == 1);
  CHECK(w[0].message == "call cycle between a, b");
}

TEST_CASE("validate: W15 the same block of the library twice") {
  const std::string cache = std::string(kLeaf) + "origin shop:cache@2\n";
  Proj p({{"a", cache}, {"b", std::string(kLeaf) + "origin shop:cache@1 lang=cpp\n"}, {"c", std::string(kLeaf) + "origin shop:undo@1\n"}});
  const auto w = with_code(p.issues(), "W15");
  REQUIRE(w.size() == 1);
  CHECK(w[0].str() == "blocks/b/block.ksl:1:1: W W15 b: a is the block cache of the library too: one is enough, whoever calls this one can call that");
}

TEST_CASE("validate: W16 a language the project does not have, or that nobody tells (ADR 0120)") {
  const auto says = [](const std::string& langs, const std::string& lines) {
    test::TempDir d("langs");
    test::write(d / "project.ksl", "@project p\nlang    " + langs + "\n");
    test::write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind    entry\nthread  main\ncall    near:f\n");
    test::write(d / "blocks/near/block.ksl", "@block near\n" + std::string(kLeaf) + "fn f() -> void\n");
    test::write(d / "blocks/far/block.ksl", "@block far\n" + std::string(kLeaf) + "fn g() -> void\n" + lines);
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& i : project::check_schema(*s)) {
      if (i.code == "W16") out += i.block + ": " + i.message + "\n";
    }
    return out;
  };
  CHECK(says("javascript python", "") == "far: javascript or python? No link and no file tells the language of this block: a line lang on its card does\n");
  CHECK(says("javascript python", "lang python\n").empty());
  CHECK(says("javascript python", "call near:f\n").empty());  // it runs with the one it calls
  CHECK(says("javascript python", "lang rust\n") == "far: the project has no rust: add it to the line lang of project.ksl\n");
  CHECK(says("javascript", "").empty());
  CHECK(says("javascript typescript", "").empty());  // either will do
  CHECK(says("auto", "lang python\n").empty());
  CHECK(says("cpp python", "lang python\n").empty());  // it lies and is tested as Python, beside the C++ that CMake builds (ADR 0132)
  CHECK(says("cpp python", "lang rust\n") == "far: the project has no rust: add it to the line lang of project.ksl\n");
}

TEST_CASE("schema: beside C++ a block is in the language its card says, or it is C++ (T-0022)") {
  const auto loaded = [](const std::string& langs) {
    test::TempDir d("langs");
    test::write(d / "project.ksl", "@project p\nlang    " + langs + "\n");
    const auto card = [&](const std::string& id, const std::string& kind, const std::string& more) { test::write(d / ("blocks/" + base::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose p\nkind    " + kind + "\n" + more); };
    card("app", "entry", "thread  main\ncall    near:f\n");
    card("near", "leaf", "thread any\nfn f() -> void\n");
    card("tools", "group", "lang python\n");
    card("tools.draw", "leaf", "thread any\ncall near:f\n");
    card("tools.fast", "leaf", "thread any\nlang cpp\n");
    card("cache", "leaf", "thread any\norigin shop:cache@1 lang=python\n");
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& b : s->blocks) {
      if (b.has_code()) out += b.id + (project::flat_block(s->project, b) ? ":flat:" : ":") + b.language + " ";
    }
    return out;
  };
  CHECK(loaded("cpp python") == "app: cache:flat:python near: tools.draw:flat:python tools.fast: ");
  CHECK(loaded("python") == "app:flat:python cache:flat:python near:flat:python tools.draw:flat:python tools.fast:flat:cpp ");
}

TEST_CASE("validate: W06 leaf without inv") {
  Proj p({{"a", "purpose p\nkind leaf\nthread main\n"}});
  auto w = with_code(p.issues(), "W06");
  REQUIRE(w.size() == 1);
  CHECK(w[0].str() == "blocks/a/block.ksl:1:1: W W06 a: leaf has no inv");
}

TEST_CASE("validate: syntax errors in a card become issues and other cards still load") {
  Proj p({{"a", "purpose p\nkind leaf\ninv x\ncolour red\n"}, {"b", std::string(kLeaf)}});
  auto s = p.schema();
  CHECK(s.find("a") == nullptr);
  CHECK(s.find("b") != nullptr);
  auto e = with_code(project::check_schema(s), "S03");
  REQUIRE(e.size() == 1);
  CHECK(e[0].str() == "blocks/a/block.ksl:5:1: E S03 a: unknown directive 'colour' in @block");
}

TEST_CASE("validate: links and data-flow order of the wavkit schema") {
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  auto links = s->links();
  auto it = std::find_if(links.begin(), links.end(), [](const project::LinkInfo& l) {
    return l.src_block == "stream.ring" && l.dst_block == "dsp.chain";
  });
  REQUIRE(it != links.end());
  CHECK(it->kind == project::LinkKind::Data);
  CHECK(it->thread_src == "any");
  CHECK(it->thread_dst == "main");
  CHECK_FALSE(it->crosses_threads());
  std::vector<std::string> top;
  for (const auto* b : s->ordered_children("")) top.push_back(b->id);
  CHECK(top == std::vector<std::string>{"app", "io", "stream", "dsp", "mix", "shared"});
  std::vector<std::string> dsp;
  for (const auto* b : s->ordered_children("dsp")) dsp.push_back(b->id);
  CHECK(dsp == std::vector<std::string>{"dsp.chain", "dsp.echo", "dsp.gain", "dsp.lowpass"});
}

TEST_CASE("validate: files of imported blocks (E09) and use of imported leaves") {
  Proj p({{"a", std::string(kLeaf) + "files src/a.cpp src/a.hpp\nuse b\n"},
          {"b", std::string(kLeaf) + "files src/b.cpp src/missing.hpp\n"},
          {"c", std::string(kLeaf) + "files src/a.cpp\n"},
          {"d", std::string(kLeaf) + "files blocks/a/x.cpp\n"}});
  kk::test::write(p.dir / "src/a.cpp", "int a;\n");
  kk::test::write(p.dir / "src/a.hpp", "#pragma once\n");
  kk::test::write(p.dir / "src/b.cpp", "int b;\n");
  kk::test::write(p.dir / "blocks/a/x.cpp", "int x;\n");
  auto all = p.issues();
  auto e = with_code(all, "E09");
  REQUIRE(e.size() == 2);
  CHECK(e[0].message == "files: 'src/a.cpp' already belongs to a");
  CHECK(e[1].message == "files: 'blocks/a/x.cpp' is inside the folder of block a");
  // A file that is not written yet only warns: the schema may come before the code.
  auto w = with_code(all, "W07");
  REQUIRE(w.size() == 1);
  CHECK(w[0].message == "files: 'src/missing.hpp' does not exist yet");
  CHECK(w[0].severity == 'W');
  // "use b" of an imported leaf is allowed (types-only dependency), unlike a native leaf.
  CHECK(with_code(all, "E03").empty());
  auto s = p.schema();
  CHECK(s.find("a")->external());
  CHECK(s.find("a")->file_list() == std::vector<std::string>{"src/a.cpp", "src/a.hpp"});
  CHECK(!s.find("app")->external());
}

TEST_CASE("validate: files is not allowed in a group, paths must be project-relative") {
  Proj p({{"g", "purpose g\nkind group\nfiles src/a.cpp\n"}, {"g.x", kLeaf}});
  kk::test::write(p.dir / "src/a.cpp", "int a;\n");
  auto e = with_code(p.issues(), "E08");
  REQUIRE(e.size() == 1);
  CHECK(e[0].message == "'files' is not allowed in a group block");
  auto bad = project::parse_block_text("@block x\npurpose p\nkind leaf\nfiles ../a.cpp\n", "x.ksl");
  REQUIRE(!bad);
  CHECK(bad.error().code == "S04");
  CHECK(!project::parse_block_text("@block x\npurpose p\nkind leaf\nfiles /abs/a.cpp\n", "x.ksl"));
}

TEST_CASE("validate: issues_summary keeps errors and counts warnings per code") {
  std::vector<project::Issue> issues;
  auto add = [&](const char* code, char sev, const char* block, int n) {
    for (int k = 0; k < n; ++k) {
      project::Issue i;
      i.code = code;
      i.severity = sev;
      i.block = block;
      i.message = std::string("m") + std::to_string(k);
      issues.push_back(i);
    }
  };
  add("E03", 'E', "a", 1);
  add("D09", 'W', "x.y", 40);
  add("W05", 'W', "z", 3);
  add("W04", 'W', "game.ball", 2);
  auto s = project::issues_summary(issues);
  CHECK(kk::base::contains(s, "E E03 a: m0"));
  CHECK(kk::base::contains(s, "warnings by code: D09 x40, W04 x2, W05 x3"));
  CHECK(std::count(s.begin(), s.end(), '\n') == 1 + 1 + 2 + 2 + 2);  // error, counts, 2 examples per code
  // Issues of the block in focus are shown in full.
  auto f = project::issues_summary(issues, 0, {"game"});
  CHECK(kk::base::contains(f, "W W04 game.ball: m1"));
  CHECK_FALSE(kk::base::contains(f, "e.g."));
}

TEST_CASE("schema: the target name of a block is its id with underscores") { CHECK(project::target_name("stream.ring") == "stream_ring"); }

TEST_CASE("validate: the lines of a formula belong to a block with code (ADR 0095)") {
  Proj p({{"lib", "purpose a library\nkind group\npart all\ngive all.G1 keeps(order)\nneed all.A1 keeps(order)\nproof all.G1 \"t\"\narea defines=x\n"},
          {"lib.core", "purpose the core\nkind leaf\ninv holds\npart all\n"}});
  const auto e08 = with_code(p.issues(), "E08");
  CHECK(e08.size() == 5);
  for (const auto& i : e08) CHECK(i.block == "lib");
}

TEST_CASE("validate: formulas are checked with the words of the project (ADR 0095)") {
  const std::string table = "purpose tables\nkind leaf\ninv holds\npart table f\ngive table.G1 builds(fse_table) ev=f\n";
  Proj p({{"lib", "purpose a library\nkind group\n"},
          {"lib.core",
           "purpose the core\nkind leaf\ninv holds\npart seq g\ngive seq.G1 decodes(sequnce) ev=g rely=\"A1 & lib.fse:table.G1\"\nneed seq.A1 builds(fse_table) "
           "by=lib.fse:table.G1\n"
           "need seq.A2 builds(fse_table) by=lib.fse:table.G9\nneed seq.A3 builds(fse_table) by=lib.nothing\nneed seq.A4 reads(sequence) by=outside\n"
           "need seq.A5 reads(sequence) by=lib.fse\n"},
          {"lib.fse", table}});
  kk::test::write(p.dir / "words.ksl", "@words t\ntype    fse_table \"a table\"\ntype    sequence \"a match\"\n");
  const auto s = p.schema();
  CHECK(s.words.find("fse_table") != nullptr);
  const auto g = [&](std::string_view code) { return with_code(p.issues(), code); };
  REQUIRE(g("G03").size() == 1);
  CHECK(g("G03")[0].block == "lib.core");
  CHECK(g("G03")[0].severity == 'E');
  CHECK(g("G03")[0].str().starts_with("blocks/lib/core/block.ksl:6:1: E G03 lib.core: "));
  REQUIRE(g("G07").size() == 1);
  CHECK(base::contains(g("G07")[0].message, "lib.nothing"));
  REQUIRE(g("G23").size() == 1);  // the guarantee it named is gone: the need is looked at again, nothing is broken
  CHECK(g("G23")[0].severity == 'W');
  CHECK(base::contains(g("G23")[0].message, "lib.fse:table.G9"));
}

TEST_CASE("validate: a dictionary that cannot be read is an issue of its file, the project still loads (ADR 0095)") {
  Proj p({{"core", "purpose the core\nkind leaf\ninv holds\n"}});
  CHECK(p.schema().words.own().empty());
  CHECK(p.schema().words.predicate("parses") != nullptr);
  kk::test::write(p.dir / "words.ksl", "@words t\ntype    Big \"x\"\n");
  const auto issues = p.issues();
  REQUIRE(with_code(issues, "S04").size() == 1);
  CHECK(with_code(issues, "S04")[0].loc.file == "words.ksl");
  CHECK(with_code(issues, "S04")[0].loc.line == 2);
  CHECK(p.schema().find("core") != nullptr);
  kk::test::write(p.dir / "words.ksl", "@words t\ntype    big is=huge \"x\"\n");
  const auto unknown = with_code(p.issues(), "G09");
  REQUIRE(unknown.size() == 1);
  CHECK(unknown[0].str().starts_with("words.ksl:2:1: E G09"));
}
