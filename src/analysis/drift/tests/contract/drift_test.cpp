#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/test/broken.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;

namespace {

// A small web page of three blocks, loaded from files (docs/adr/0086).
struct Page {
  test::TempDir d{"page"};
  Page() {
    test::write(d / "project.ksl", "@project site\nlang    html css javascript\n");
    card("app", "kind entry\nthread ui\ncall gallery:render\nuse theme\n");
    card("gallery", "kind leaf\nthread ui\nfn render(root) -> void\n");
    card("theme", "kind shared\nthread ui\n");
    html("<link rel=\"stylesheet\" href=\"../theme/theme.css\">\n<script src=\"../gallery/gallery.js\"></script>\n<script src=\"app.js\"></script>\n");
    test::write(d / "blocks/app/app.js", "gallery.render(document.body);\n");
    test::write(d / "blocks/gallery/gallery.js", "var gallery = { render: function (root) { return root; } };\n");
    test::write(d / "blocks/theme/theme.css", "body { margin: 0 }\n");
  }
  void card(const std::string& id, const std::string& lines) { test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines); }
  void html(const std::string& head) { test::write(d / "blocks/app/index.html", "<!doctype html>\n" + head + "<img src=\"https://x.org/a.png\">\n"); }
  std::vector<project::Issue> d11() {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::vector<project::Issue> out;
    for (auto& i : analysis::check_drift(*s)) {
      if (i.code == "D11") out.push_back(i);
    }
    return out;
  }
};

}  // namespace

TEST_CASE("drift: the reference project is clean") {
  Broken p;
  auto issues = p.drift();
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(issues.empty());
}

TEST_CASE("drift D01: include of another block's impl/") {
  Broken p;
  test::write(p / "blocks/stream/ring/impl/ring_internal.hpp", "#pragma once\n");
  p.edit("blocks/stream/pump/impl/pump.cpp", "#include \"reader.hpp\"", "#include \"reader.hpp\"\n#include \"ring_internal.hpp\"");
  auto d = p.with("D01");
  REQUIRE(d.size() == 1);
  CHECK(d[0].severity == 'E');
  CHECK(d[0].block == "stream.pump");
  CHECK(d[0].loc.file == "blocks/stream/pump/impl/pump.cpp");
}

TEST_CASE("drift D02: include of an api/ without a link") {
  Broken p;
  p.edit("blocks/stream/pump/impl/pump.cpp", "#include \"reader.hpp\"", "#include \"reader.hpp\"\n#include \"chain.hpp\"");
  auto d = p.with("D02");
  REQUIRE(d.size() == 1);
  CHECK(d[0].str() == "blocks/stream/pump/impl/pump.cpp:10: E D02 stream.pump: includes dsp.chain api without link");
  // The entry may include every leaf api (8.2): no D02 for compose.cpp.
  CHECK(std::none_of(d.begin(), d.end(), [](const project::Issue& i) { return i.block == "app"; }));
}

TEST_CASE("drift D02: what the entry uses and its card does not say is a warning, once for each block (ADR 0123)") {
  test::TempDir d{"entry"};
  test::write(d / "project.ksl", "@project shop\nlang    python\n");
  const auto card = [&](const std::string& id, const std::string& lines) { test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\nthread main\n" + lines); };
  card("app", "kind entry\ncall login:sign_in\n");
  card("login", "kind leaf\norigin shop:login@1 takes=passwords\nfn sign_in(name) -> answer\n");
  card("sessions", "kind leaf\nfn open(user) -> token\n");
  card("passwords", "kind leaf\nfn check(password) -> bool\n");  // handed to login: the schema shows that
  test::write(d / "blocks/passwords/passwords.py", "def check(password):\n    return True\n");
  test::write(d / "blocks/login/login.py", "def sign_in(name):\n    return name\n");
  test::write(d / "blocks/sessions/sessions.py", "def open(user):\n    return user\n");
  test::write(d / "blocks/app/app.py", "import sessions\nfrom login import sign_in\nfrom sessions import open\nfrom passwords import check\nsign_in('me')\n");
  const auto s = project::load_schema(d.path());
  REQUIRE(s);
  std::vector<std::string> found;
  for (const auto& i : analysis::check_drift(*s)) {
    if (i.code == "D02") found.push_back(i.str());
  }
  CHECK_MESSAGE((found == std::vector<std::string>{"blocks/app/app.py:1: W D02 app: uses sessions, the card has no link: the schema does not show it"}), base::join(found, "\n"));
}

TEST_CASE("drift D02: a composition root wires blocks that have their links among themselves, one without any is named (ADR 0123)") {
  Broken p;  // its entry reads every api/ (5.7), and the schema shows them all: chain -> gain, pump -> ring
  CHECK(p.with("D02").empty());
  test::write(p / "blocks/dsp/wide/block.ksl", "@block dsp.wide\npurpose makes it wide\nkind leaf\nthread main\nfn widen(Frame[]) -> void\ninv i\n");
  test::write(p / "blocks/dsp/wide/api/wide.hpp", "#pragma once\nnamespace wavkit::dsp { void widen(); }\n");
  p.edit("blocks/app/impl/compose.cpp", "#include \"chain.hpp\"", "#include \"chain.hpp\"\n#include \"wide.hpp\"");
  const auto d = p.with("D02");
  REQUIRE(d.size() == 1);
  CHECK(d[0].severity == 'W');
  CHECK(d[0].message == "uses dsp.wide, the card has no link: the schema does not show it");
}

TEST_CASE("drift D02: a relative path into another block's api/ is no way around the link (BUG-01)") {
  for (const char* inc : {"../../../dsp/chain/api/chain.hpp", "../../dsp/chain/api/chain.hpp", "../../../../blocks/dsp/chain/api/chain.hpp"}) {
    CAPTURE(inc);
    Broken p;
    p.edit("blocks/stream/pump/impl/pump.cpp", "#include \"reader.hpp\"",
           std::string("#include \"reader.hpp\"\n#include \"") + inc + "\"");
    auto d = p.with("D02");
    REQUIRE(d.size() == 1);
    CHECK(d[0].str() == "blocks/stream/pump/impl/pump.cpp:10: E D02 stream.pump: includes dsp.chain api without link");
  }
}

TEST_CASE("drift D01: a relative path into another block's impl/ is caught") {
  Broken p;
  test::write(p / "blocks/stream/ring/impl/ring_internal.hpp", "#pragma once\n");
  p.edit("blocks/stream/pump/impl/pump.cpp", "#include \"reader.hpp\"",
         "#include \"reader.hpp\"\n#include \"../../ring/impl/ring_internal.hpp\"");
  auto d = p.with("D01");
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "stream.pump");
}

TEST_CASE("drift D03: port type missing from the api/") {
  Broken p;
  p.edit("blocks/stream/ring/block.ksl", "out     pop Frame[]", "out     pop Chunk[]");
  auto d = p.with("D03");
  REQUIRE(d.size() == 1);
  CHECK(base::contains(d[0].message, "type 'Chunk' of out pop not found"));
}

TEST_CASE("drift D04: fn of the card not declared in api/ (and soft parameter check)") {
  Broken p;
  p.edit("blocks/stream/ring/block.ksl", "fn      fill() -> size_t", "fn      fill() -> size_t\nfn      reset() -> void");
  p.edit("blocks/dsp/gain/block.ksl", "fn      set_gain(float) -> void", "fn      set_gain(float, float) -> void");
  auto d = p.with("D04");
  REQUIRE(d.size() == 2);
  CHECK(d[0].block == "dsp.gain");
  CHECK(d[0].severity == 'W');
  CHECK(d[1].block == "stream.ring");
  CHECK(d[1].severity == 'E');
  CHECK(base::contains(d[1].message, "reset()"));
}

TEST_CASE("drift D03, D04: code without its header is an error, a design without both is none (T-0006)") {
  // Test_game: input and six others had code and no api/, the check said 0 errors, the build "input/api/input.hpp: No such file or directory".
  test::TempDir d{"no_header"};
  test::write(d / "project.ksl", "@project game\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  test::write(d / "blocks/input/block.ksl",
              "@block input\npurpose p\nkind leaf\nthread main\nout     keys KeySet\nfn pressed(key: int) -> bool\nfn released(key: int) -> bool\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind entry\nthread main\nfn run() -> int\ncall input:pressed\n");
  test::write(d / "blocks/app/impl/main.cpp", "int main() { return input::pressed(1); }\n");  // nobody includes the entry: it needs no header
  auto found = [&] {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::vector<project::Issue> out;
    for (auto& i : analysis::check_drift(*s)) {
      if (i.code == "D03" || i.code == "D04") out.push_back(i);
    }
    return out;
  };
  CHECK(found().empty());  // designed
  test::write(d / "blocks/input/impl/input.cpp", "// karkas:skeleton\n// block: input\n");
  CHECK(found().empty());
  const std::string code = "namespace input { bool pressed(int key) { return key > 0; }\nbool released(int key) { return key == 0; } }\n";
  test::write(d / "blocks/input/impl/input.cpp", "#include \"input/api/input.hpp\"\n" + code);
  const auto issues = found();
  REQUIRE(issues.size() == 2);
  CHECK_MESSAGE(base::contains(issues[0].message, "type 'KeySet' of out keys"), issues[0].message);
  CHECK(issues[1].code == "D04");
  CHECK(issues[1].severity == 'E');
  CHECK(issues[1].block == "input");
  CHECK(issues[1].loc.file == "blocks/input/block.ksl");
  CHECK(issues[1].loc.line == 6);
  CHECK(issues[1].message == "the block has code, but no header in api/ declares pressed(), released() of its card");
  test::write(d / "blocks/input/api/input.hpp", "#pragma once\nnamespace input { struct KeySet {}; bool pressed(int key); bool released(int key); }\n");
  CHECK(found().empty());
}

TEST_CASE("drift D04: a card's return type that is not the code's is a warning, std:: does not count (ADR 0029)") {
  Broken p;
  p.edit("blocks/stream/ring/block.ksl", "fn      fill() -> size_t", "fn      fill() -> int");
  auto d = p.with("D04");
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "stream.ring");
  CHECK(d[0].severity == 'W');
  CHECK(d[0].message == "fn fill returns int in the card but std::size_t in the code");
  // The reference project says "-> size_t" over "std::size_t fill() const": the same type, no issue.
  Broken clean;
  CHECK(clean.with("D04").empty());
}

TEST_CASE("drift D05: api/ changed after freezing") {
  Broken p;
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  auto files = analysis::collect_code_files(*s);
  REQUIRE(project::StateStore(p.path()).freeze_api("stream.ring", analysis::block_api_hash(files, "stream.ring")));
  CHECK(p.with("D05").empty());
  p.edit("blocks/stream/ring/api/ring.hpp", "[[nodiscard]] virtual std::size_t fill() const = 0;",
         "[[nodiscard]] virtual std::size_t fill() const = 0;\n  virtual void reset() = 0;");
  auto d = p.with("D05");
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "stream.ring");
}

TEST_CASE("drift D06: orphan code files") {
  Broken p;
  test::write(p / "blocks/stream/ring/scratch.cpp", "int x;\n");
  test::write(p / "src/orphan.cpp", "int y;\n");
  test::write(p / "tests/support/fake_clock.hpp", "struct FakeClock {};\n");  // helpers the tests of several blocks share
  test::write(p / "shop/cache/node.ksl", "@node cache\n");                    // a node of the shop is code for other projects (ADR 0096)
  test::write(p / "shop/cache/cpp/impl/cache.cpp", "int z;\n");
  auto d = p.with("D06");
  REQUIRE(d.size() == 2);
  CHECK(d[0].loc.file == "blocks/stream/ring/scratch.cpp");
  CHECK(d[1].loc.file == "src/orphan.cpp");
  const test::ClosedFolder closed(p / "data");  // it ended the program (T-0043)
  CHECK(p.with("D06").size() == 2);
}

TEST_CASE("drift D08: leaf without contract tests") {
  Broken p;
  std::filesystem::remove_all(p / "blocks/dsp/gain/tests/contract");
  auto d = p.with("D08");
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "dsp.gain");
  CHECK(d[0].severity == 'W');
}

TEST_CASE("drift D09: call into a block without a call link (heuristic)") {
  Broken p;
  p.edit("blocks/mix/impl/mix.cpp", "    out.assign(len, Frame{});", "    out.assign(len, Frame{});\n    set_cutoff(1.0f, 2.0f);");
  auto d = p.with("D09");
  REQUIRE(d.size() == 1);
  CHECK(d[0].severity == 'W');
  CHECK(d[0].block == "mix");
  CHECK(base::contains(d[0].message, "set_cutoff() of dsp.lowpass"));
}

TEST_CASE("drift D09: a qualified call of another class or of the standard library is no call into the block (T-0007)") {
  Broken p;
  p.edit("blocks/mix/impl/mix.cpp", "    out.assign(len, Frame{});",
         "    out.assign(len, Frame{});\n    std::set_cutoff(1.0f, 2.0f);\n    clock::set_cutoff(1.0f, 2.0f);\n"
         "    ::set_cutoff(1.0f, 2.0f);\n    auto set_cutoff = [] {};\n    set_cutoff();");
  CHECK(p.with("D09").empty());
  // Through the namespace of the block it is one.
  p.edit("blocks/mix/impl/mix.cpp", "    std::set_cutoff(1.0f, 2.0f);", "    wk::set_cutoff(1.0f, 2.0f);");
  CHECK(p.with("D09").size() == 1);
}

TEST_CASE("drift D09: a call with :: in front means what is in no namespace, a call of the system among others") {
  Broken p;
  p.edit("blocks/mix/impl/mix.cpp", "    out.assign(len, Frame{});", "    out.assign(len, Frame{});\n    ::set_cutoff(1.0f, 2.0f);");
  CHECK(p.with("D09").empty());
  p.edit("blocks/dsp/lowpass/api/lowpass.hpp", "namespace wk {", "void set_cutoff(float hz, float q);\n\nnamespace wk {");
  CHECK(p.with("D09").size() == 1);
}

TEST_CASE("drift D09: a method is meant only where its class is known, x.at() of an array is not that of a scheduler (ADR 0096)") {
  test::TempDir d("d09");
  test::write(d / "project.ksl", "@project notes\nlang    javascript\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose starts\nkind    entry\nthread  main\n");
  test::write(d / "blocks/timer/block.ksl", "@block timer\npurpose calls at a time\nkind    leaf\nthread  main\nfn      at(time) -> void\nfn      later(time) -> void\ninv     calls\n");
  test::write(d / "blocks/timer/timer.js", "export class Timer {\n  at(time) { return time; }\n}\nexport function later(time) { return time; }\n");
  test::write(d / "blocks/list/block.ksl", "@block list\npurpose keeps a list\nkind    leaf\nthread  main\nfn      last(rows) -> text\ninv     keeps\n");
  auto says = [&](const std::string& code) {
    test::write(d / "blocks/list/list.js", code);
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D09") out += i.message + "\n";
    }
    return out;
  };
  CHECK(says("export function last(rows) { return rows.at(-1); }\n").empty());
  CHECK(base::contains(says("export function last(rows) { return new Timer().at(-1); }\n"), "at() of timer"));
  CHECK(base::contains(says("export function last(rows) { return later(rows); }\n"), "later() of timer"));
  // What an object calls on itself is its own.
  CHECK(says("export class List {\n  constructor(later) { this.later = later; }\n  last(rows) { return this.later(rows); }\n}\n").empty());
  // A name of the file is enough, wherever it stands.
  CHECK(base::contains(says("const timer = new Timer();\nexport function last(rows) { return timer.at(-1); }\n"), "at() of timer"));
  // So is the file of the block: what a function of it returns has no name here.
  CHECK(base::contains(says("import { make } from '../timer/timer.js';\nexport function last(rows) { return make().at(-1); }\n"), "at() of timer"));
}

TEST_CASE("drift D09: a method of a linked block is that one, also where nobody names its class (ADR 0096)") {
  test::TempDir d("d09");
  test::write(d / "project.ksl", "@project notes\nlang    python\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose starts\nkind    entry\nthread  main\n");
  test::write(d / "blocks/model/block.ksl", "@block model\npurpose holds the blocks\nkind    leaf\nthread  main\nfn      blocks() -> list\ninv     holds\n");
  test::write(d / "blocks/model/model.py", "class Block:\n    def has_code(self):\n        return True\n\n\ndef blocks():\n    return [Block()]\n");
  test::write(d / "blocks/init/block.ksl", "@block init\npurpose starts a project\nkind    leaf\nthread  main\nfn      has_code(folder) -> bool\ninv     starts\n");
  test::write(d / "blocks/init/init.py", "def has_code(folder):\n    return False\n");
  test::write(d / "blocks/count/count.py", "def count(rows):\n    return sum(1 for b in rows if b.has_code())\n");
  auto says = [&](const std::string& link) {
    test::write(d / "blocks/count/block.ksl", "@block count\npurpose counts\nkind    leaf\nthread  main\nfn      count(rows) -> int\ninv     counts\n" + link);
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D09") out += i.message + "\n";
    }
    return out;
  };
  CHECK(says("call    model:blocks\n").empty());
  // Which of two it is nobody can tell without the types: nothing is said, as before.
  CHECK(says("").empty());
}

TEST_CASE("drift D09: in C++ a call through an object is no call of a free function (ADR 0096)") {
  Broken p;
  p.edit("blocks/mix/impl/mix.cpp", "    out.assign(len, Frame{});", "    out.assign(len, Frame{});\n    options.make_lowpass();");
  CHECK(p.with("D09").empty());
  p.edit("blocks/mix/impl/mix.cpp", "    options.make_lowpass();", "    make_lowpass();");
  CHECK(p.with("D09").size() == 1);
}

TEST_CASE("drift D09: a call on an object means a block only where the object can be that block (bugs.txt 36)") {
  test::TempDir d("d09");
  test::write(d / "project.ksl", "@project cafe\nlang    javascript html css python\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose starts\nkind    entry\nthread  main\n");
  const auto leaf = [&](const std::string& id, const std::string& fns, const std::string& file, const std::string& code) {
    const auto dir = "blocks/" + base::replace_all(id, ".", "/");
    test::write(d / (dir + "/block.ksl"), "@block " + id + "\npurpose p\nkind    leaf\nthread  main\n" + fns + "inv     i\n");
    if (!file.empty()) test::write(d / (dir + "/" + file), code);
  };
  test::write(d / "blocks/world/block.ksl", "@block world\npurpose the room\nkind    group\n");
  leaf("world.grid", "fn      floor(x) -> int\nfn      join(a, b) -> text\n", "grid.js",
       "export function floor(x) { return x; }\nexport function join(a, b) { return a + b; }\n");
  leaf("draw", "fn      render(scene) -> void\n", "draw.js", "export function render(scene) { return scene; }\n");
  leaf("dish", "fn      jar(o) -> void\n", "dish.py", "def jar(o):\n    return o\n");
  const auto says = [&](const std::string& file, const std::string& code) {
    std::error_code ec;
    std::filesystem::remove(d / "blocks/other/other.js", ec);
    std::filesystem::remove(d / "blocks/other/other.py", ec);
    leaf("other", "", file, code);
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D09") out += i.message + "\n";
    }
    return out;
  };
  // Of the language, of a library, of a text, of what a call returned.
  CHECK(says("other.js", "export function size(x, parts) {\n  const n = Math.floor(x);\n  return parts.join(', ') + [n].join('') + rows().join() + path.join(n);\n}\n").empty());
  CHECK(says("other.js", "import path from 'node:path';\nexport const at = path.join('a', 'b');\n").empty());
  // A block of Python calls nothing of a script, whatever the names.
  CHECK(says("other.py", "import os\nimport bpy\n\n\ndef shoot(scene):\n    bpy.ops.render.render(write_still=True)\n    return os.path.join('a', 'b') + render(scene)\n").empty());
  // A function in a function, a parameter, a method that is written down.
  CHECK(says("other.py", "def cook(o):\n    def jar(o):\n        return o\n    return jar(o)\n\n\ndef boil(jar):\n    return jar(1)\n").empty());
  CHECK(says("other.js", "export function make(render) {\n  function floor(x) { return x; }\n  return { join(a, b) {\n    return floor(a) + render(b);\n  } };\n}\n").empty());
  // By its name the object is the block, however it is reached, and a plain call is one as before.
  for (const std::string on : {"grid.", "world.grid.", "window.world_grid.", "worldGrid.", ""}) {
    CHECK_MESSAGE(base::contains(says("other.js", "export function size(x) {\n  return " + on + "floor(x);\n}\n"), "floor() of world.grid"), on);
  }
  CHECK(base::contains(says("other.py", "def shelf(o):\n    return jar(o)\n"), "jar() of dish"));
  CHECK(base::contains(says("other.py", "import dish\n\n\ndef shelf(o):\n    return dish.jar(o)\n"), "jar() of dish"));
}

TEST_CASE("drift D09: a function of a shared block reached through the header of a neighbour needs the use line (T-0013)") {
  test::TempDir d{"shared_call"};
  test::write(d / "project.ksl", "@project site\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  const auto block = [&](const std::string& id, const std::string& lines, const std::string& api, const std::string& impl) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nthread main\n" + lines);
    if (!api.empty()) test::write(d / ("blocks/" + id + "/api/" + id + ".hpp"), "#pragma once\n" + api);
    if (!impl.empty()) test::write(d / ("blocks/" + id + "/impl/" + id + ".cpp"), impl);
  };
  block("records", "kind shared\n", "namespace records { bool in_scope(int block); }\n", "namespace records { bool in_scope(int block) { return block > 0; } }\n");
  block("desk", "kind leaf\nfn seat() -> int\nuse records\n", "#include \"records.hpp\"\nnamespace desk { int seat(); }\n", "namespace desk { int seat() { return 1; } }\n");
  const auto says = [&](const std::string& links, const std::string& code) {
    block("designer", "kind leaf\nfn look() -> bool\ncall desk:seat\n" + links, "namespace designer { bool look(); }\n",
          "#include \"desk.hpp\"\nnamespace designer { bool look() { return " + code + "; } }\n");
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D09") out += i.block + ": " + i.message + "\n";
    }
    return out;
  };
  CHECK(says("", "records::in_scope(desk::seat())") == "designer: calls in_scope() of records without a use line (heuristic)\n");
  CHECK(says("use records\n", "records::in_scope(desk::seat())").empty());
  // Without its namespace the name alone says too little of a block everybody may use.
  CHECK(says("", "in_scope(desk::seat())").empty());
}

TEST_CASE("drift D10: a call named only in a comment is not made, whatever a comment looks like in the language (ADR 0123)") {
  test::TempDir d{"comment_call"};
  test::write(d / "project.ksl", "@project shop\nlang    python\n");
  test::write(d / "blocks/cart/block.ksl", "@block cart\npurpose p\nkind leaf\nthread any\nfn total(items) -> int\n");
  test::write(d / "blocks/cart/cart.py", "def total(items):\n    return sum(items)\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind entry\nthread main\ncall cart:total\n");
  const auto makes_it = [&](const std::string& code) {
    test::write(d / "blocks/app/app.py", code);
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    return std::ranges::none_of(analysis::check_drift(*s), [](const project::Issue& i) { return i.code == "D10"; });
  };
  CHECK_FALSE(makes_it("print(3)  # total() comes later\n"));
  CHECK_FALSE(makes_it("def shown():\n    \"\"\"What total() gives, don't ask.\"\"\"\n    return 3\n"));
  CHECK(makes_it("from cart import total\nprint(total([1]))\n"));
  CHECK(makes_it("from cart import total\nshow('#fff', key=total)\n"));  // no comment begins in a string
}

TEST_CASE("drift D10: imported code is not held to it, whoever asks hears which call of its card is gone (ADR 0123)") {
  test::TempDir d{"drift_imported_calls"};
  test::write(d / "project.ksl", "@project old\nlang    python\n");
  test::write(d / "blocks/score/block.ksl", "@block score\npurpose counts\nkind leaf\nthread any\nfn total(items) -> int\n");
  test::write(d / "blocks/score/score.py", "def total(items):\n    return sum(items)\n");
  test::write(d / "blocks/scene/block.ksl", "@block scene\npurpose shows\nkind leaf\nthread any\nfiles lib/scene.py\nfn show(items) -> None\ncall score:total\n");
  const auto missing = [&](const std::string& code) {
    test::write(d / "lib/scene.py", code);
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    CHECK(std::ranges::none_of(analysis::check_drift(*s), [](const project::Issue& i) { return i.code == "D10"; }));
    analysis::IndexFacts facts;
    facts.files = analysis::collect_code_files(*s);
    const auto analyzer = analysis::code_analyzer();
    for (const auto& f : facts.files) facts.facts[f.path] = analyzer->analyze(f, test::read(d / f.path));
    return analysis::imported_calls_missing(*s, facts);
  };
  CHECK(missing("from score import total\n\ndef show(items):\n    print(total(items))\n").empty());
  const auto gone = missing("def show(items):\n    pass  # total() comes later\n");
  REQUIRE(gone.size() == 1);
  CHECK(gone[0].block == "scene");
  CHECK(gone[0].message == "the card calls score:total, the code never does");
}

TEST_CASE("drift D10: a call link of the card that the code never makes (ADR 0085)") {
  // Test_game: the card of app said call window:launch, its code opened no window and the ticket was closed as done.
  test::TempDir d{"dead_call"};
  test::write(d / "project.ksl", "@project game\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  auto leaf = [&](const std::string& id, const std::string& lines, const std::string& api, const std::string& impl) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\n" + lines);
    if (!api.empty()) test::write(d / ("blocks/" + id + "/api/" + id + ".hpp"), "#pragma once\n" + api);
    if (!impl.empty()) test::write(d / ("blocks/" + id + "/impl/" + id + ".cpp"), impl);
  };
  leaf("window", "kind leaf\nthread main\nfn launch() -> void\nfn present() -> void\n", "namespace window { void launch(); void Present(); }\n",
       "namespace window { void launch() {}\nvoid Present() {} }\n");
  leaf("input", "kind leaf\nthread main\nfn poll() -> int\n", "namespace input { int poll(); }\n", "namespace input { int poll() { return 1; } }\n");
  leaf("later", "kind leaf\nthread main\nfn go() -> void\n", "", "");  // designed, not written
  leaf("audio", "kind leaf\nthread main\nfn beep() -> void\n", "", "void beep() {}\n");  // written, without its header
  const std::string card = "kind entry\nthread main\ncall window:launch\ncall window:present\ncall input:poll\ncall later:go\ncall audio:beep\n";
  leaf("app", card, "", "// window::launch() comes later\nint main() {\n  auto next = &input::poll;  // a call through a pointer\n  window::Present();\n  return next();\n}\n");
  auto d10 = [&] {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::vector<project::Issue> out;
    for (auto& i : analysis::check_drift(*s)) {
      if (i.code == "D10") out.push_back(i);
    }
    return out;
  };
  auto found = d10();
  REQUIRE(found.size() == 2);
  CHECK_MESSAGE(base::contains(found[1].message, "audio:beep"), found[1].message);
  CHECK(found[0].severity == 'W');
  CHECK(found[0].block == "app");
  CHECK(found[0].loc.file == "blocks/app/block.ksl");
  CHECK(found[0].loc.line == 5);
  CHECK_MESSAGE(base::contains(found[0].message, "window:launch"), found[0].message);
  leaf("app", card, "", "void beep();\nint main() { window::launch(); window::Present(); beep(); return input::poll(); }\n");
  CHECK(d10().empty());
  std::filesystem::remove_all(d / "blocks/app/impl");  // no code yet: nothing to compare the card with
  CHECK(d10().empty());
}

TEST_CASE("drift D13: a function of api/ nobody wrote (ADR 0123)") {
  // for-birthday: make_ui() stood in a header, the program that called it was never built and the ticket was closed as done.
  test::TempDir d{"no_body"};
  test::write(d / "project.ksl", "@project game\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  auto leaf = [&](const std::string& id, const std::string& api, const std::string& impl) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind leaf\nthread main\n");
    if (!api.empty()) test::write(d / ("blocks/" + id + "/api/" + id + ".hpp"), "#pragma once\n" + api);
    if (!impl.empty()) test::write(d / ("blocks/" + id + "/impl/" + id + ".cpp"), impl);
  };
  auto d13 = [&] {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::vector<project::Issue> out;
    for (auto& i : analysis::check_drift(*s)) {
      if (i.code == "D13") out.push_back(i);
    }
    return out;
  };
  const std::string api =
      "#include <memory>\n\nstruct IUi {\n  virtual void draw() = 0;\n  ~IUi();\n};\nstruct Ask {\n  virtual ~Ask() = default;\n  Ask(const Ask&) = delete;\n};\nstd::unique_ptr<IUi> make_ui();\nvoid shown();\ninline int two() { return 2; }\n";
  leaf("ui", api, "#include \"ui.hpp\"\nvoid shown() {}\nIUi::~IUi() = default;\n");
  leaf("later", "void go();\n", "");  // designed, its code comes later
  leaf("half", "void walk();\n", "// karkas:skeleton\n");
  const auto found = d13();
  REQUIRE(found.size() == 1);
  CHECK(found[0].severity == 'W');
  CHECK(found[0].block == "ui");
  CHECK(found[0].loc.file == "blocks/ui/api/ui.hpp");
  CHECK(found[0].loc.line == 12);
  CHECK(found[0].message == "make_ui is declared in api/ and written nowhere");
  test::write(d / "blocks/old/block.ksl", "@block old\npurpose p\nkind leaf\nthread main\nfiles src/old.hpp src/old.cpp\n");  // imported code
  test::write(d / "src/old.hpp", "#pragma once\nvoid by_a_library();\n");
  test::write(d / "src/old.cpp", "int old = 1;\n");
  CHECK(d13().size() == 1);
  test::write(d / "blocks/old/api/new.hpp", "#pragma once\nvoid promised();\n");  // what a block of Karkas adds to it is asked for
  CHECK(d13().size() == 2);
  std::filesystem::remove(d / "blocks/old/api/new.hpp");
  leaf("other", "", "std::unique_ptr<IUi> make_ui() { return nullptr; }\n");  // another block may write it
  CHECK(d13().empty());
}

TEST_CASE("drift D11: a page that loads a file nobody wrote (ADR 0086)") {
  Page p;
  CHECK(p.d11().empty());
  std::filesystem::remove(p.d / "blocks/theme/theme.css");
  auto d = p.d11();
  REQUIRE(d.size() == 1);
  CHECK(d[0].severity == 'E');
  CHECK(d[0].block == "app");
  CHECK(d[0].loc.file == "blocks/app/index.html");
  CHECK(d[0].loc.line == 2);
  CHECK_MESSAGE(base::contains(d[0].message, "../theme/theme.css"), d[0].message);
  CHECK_MESSAGE(base::contains(d[0].message, "does not exist"), d[0].message);
}

TEST_CASE("drift D11: a script with export that the page loads as a classic one (ADR 0086)") {
  Page p;
  test::write(p.d / "blocks/gallery/gallery.js", "// export is only a word here\nconst s = \"export function\";\nexport function render(root) { return root; }\n");
  auto d = p.d11();
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "app");
  CHECK_MESSAGE(base::contains(d[0].message, "../gallery/gallery.js"), d[0].message);
  CHECK_MESSAGE(base::contains(d[0].message, "type=\"module\""), d[0].message);
  p.html("<link rel=\"stylesheet\" href=\"../theme/theme.css\">\n<script type=\"module\" src=\"../gallery/gallery.js\"></script>\n");
  CHECK(p.d11().empty());
  test::write(p.d / "blocks/gallery/gallery.js", "// export is only a word here\nconst s = \"\\\nexport function\";\nimport('./x.js');\n");
  p.html("<script src=\"../gallery/gallery.js\"></script>\n");
  CHECK(p.d11().empty());  // a word in a comment, a string, and the import() call are fine in a classic script
}

TEST_CASE("drift D11: only a project that is a page is asked for what its pages load, elsewhere it is a hint (ADR 0086)") {
  for (const char* lang : {"cpp", "python html", "typescript html"}) {  // a server or a build puts the files where the page asks for them
    Page p;
    test::write(p.d / "project.ksl", std::string("@project site\nlang    ") + lang + "\n");
    std::filesystem::remove(p.d / "blocks/theme/theme.css");
    auto d = p.d11();
    REQUIRE_MESSAGE(d.size() == 1, lang);
    CHECK_MESSAGE(d[0].severity == 'W', lang);
  }
}

TEST_CASE("drift: the folders of a block are named as the project calls them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  const auto edit = [&](const std::string& file, const std::string& from, const std::string& to) {
    const auto text = test::read(p / file);
    REQUIRE_MESSAGE(base::contains(text, from), file);
    test::write(p / file, base::replace_all(text, from, to));
  };
  edit("src/stream/ring/block.ksl", "fn      fill() -> size_t", "fn      fill() -> size_t\nfn      reset() -> void");
  edit("src/dsp/gain/block.ksl", "fn      set_gain(float) -> void", "fn      set_gain(float, float) -> void");
  test::write(p / "src/stream/ring/code/ring_internal.hpp", "#pragma once\n");
  edit("src/stream/pump/code/pump.cpp", "#include \"reader.hpp\"", "#include \"reader.hpp\"\n#include \"ring_internal.hpp\"");
  test::write(p / "src/mix/other/mix.cpp", "int mix() { return 1; }\n");
  std::filesystem::remove_all(p / "src/dsp/echo/checks/contract");
  const auto s = project::load_schema(p.path());
  REQUIRE(s);
  std::string said;
  for (const auto& i : analysis::check_drift(*s)) said += i.message + "\n";
  for (const std::string part : {"fn reset() -> void of the card is not declared in include/", "in the card but 1 in include/",
                                 "code/ of another block is never visible", "code file outside include/, code/, checks/, fakes/ of its block",
                                 "leaf has no contract tests (checks/contract/)"}) {
    CHECK_MESSAGE(base::contains(said, part), part << "\n" << said);
  }
  CHECK_MESSAGE(said.find("no contract tests") == said.rfind("no contract tests"), said);  // the other leaves have theirs in checks/contract/
  const auto usual = test::usual_folders(said);
  CHECK_MESSAGE(usual.empty(), usual);
}

// A project of three blocks: `pump` includes "conf.hpp", and two blocks have a file of that name (docs/adr/0133).
TEST_CASE("drift: which file an include means is what the project's build finds") {
  test::TempDir d{"built"};
  test::write(d / "project.ksl", "@project built\nlang cpp\n");
  for (const char* id : {"pump", "one", "two"}) test::write(d / ("blocks/" + std::string(id) + "/block.ksl"), "@block " + std::string(id) + "\nkind leaf\npurpose does " + id + "\n" + (std::string(id) == "pump" ? "use one\n" : ""));
  test::write(d / "blocks/one/api/conf.hpp", "#pragma once\nint one();\n");
  test::write(d / "blocks/two/api/conf.hpp", "#pragma once\nint two();\n");
  test::write(d / "blocks/pump/impl/pump.cpp", "#include \"conf.hpp\"\nint pump() { return 1; }\n");
  const auto d02 = [&] {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D02") out += i.str() + "\n";
    }
    return out;
  };
  const auto built = [&](const std::string& folders) {
    test::write(d / "build/compile_commands.json",
                "[{\"directory\": \"" + d.path().generic_string() + "\", \"file\": \"blocks/pump/impl/pump.cpp\", \"command\": \"c++ " + folders + " -c blocks/pump/impl/pump.cpp\"}]");
  };
  CHECK(d02().empty());  // it may be the one that is linked
  built("-Iblocks/two/api -Iblocks/one/api");
  CHECK(d02() == "blocks/pump/impl/pump.cpp:1: E D02 pump: includes two api without link (by compile_commands.json: if it is an old one, configure the build again)\n");
  built("-Iblocks/one/api -Iblocks/two/api");
  CHECK(d02().empty());
  // Neither of them: a file the build makes is found first.
  test::write(d / "build/gen/conf.hpp", "#pragma once\n");
  built("-Ibuild/gen -Iblocks/two/api");
  CHECK(d02().empty());
  // A list that is broken, or of another place, is none.
  for (const char* text : {"[{", "{}", "[{\"directory\": 1, \"file\": 2, \"command\": 3}]", "[{\"directory\": \"/gone\", \"file\": \"/gone/a.cpp\", \"command\": \"c++ -c a.cpp\"}]"}) {
    test::write(d / "build/compile_commands.json", text);
    CHECK(d02().empty());
  }
}
