#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/analysis/drift.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/cut.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

// kk_cut takes a piece out of the box of uncut code and says what crosses its border (docs/adr/0124).
using namespace kk;

namespace {

struct Code {
  test::TempDir d{"cut"};
  explicit Code(const std::string& lang = "cpp") {
    test::write(d / "project.ksl", "@project old\nlang    " + lang + "\n");
    test::write(d / "blocks/code/block.ksl", "@block code\npurpose all of it\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
  }
  void file(const std::string& path, const std::string& text) const { test::write(d / path, text); }
  [[nodiscard]] edit::Cut cut(std::vector<std::string> what, std::string id = {}) const {
    auto c = edit::plan_cut(d.path(), {std::move(what), std::move(id), {}});
    REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
    return *c;
  }
  [[nodiscard]] std::string refused(std::vector<std::string> what, std::string id = {}) const {
    const auto c = edit::plan_cut(d.path(), {std::move(what), std::move(id), {}});
    return c ? "cut" : c.error().message;
  }
  // The cards written, then every problem of the schema and the code.
  [[nodiscard]] std::string apply(const edit::Cut& c) const {
    const auto change = edit::propose_change(d.path(), "test", "cut", c.diff);
    REQUIRE_MESSAGE(change, (change ? "" : change.error().str()));
    const auto done = edit::apply_diff(d.path(), change->diff);
    REQUIRE_MESSAGE(done, (done ? "" : done.error().str()));
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::string said;
    for (const auto& i : project::check_schema(*s)) said += i.str() + "\n";
    for (const auto& i : analysis::check_drift(*s)) said += i.str() + "\n";
    return said;
  }
  [[nodiscard]] std::string card(const std::string& id) const { return test::read(d / "blocks" / id / "block.ksl"); }
};

std::string text(const edit::Border& b) {
  std::string out;
  for (const auto& [way, list] : {std::pair("in", &b.in), std::pair("out", &b.out)}) {
    for (const auto& c : *list) out += std::string(way) + " " + c.block + " " + c.signature + " " + c.file + ":" + std::to_string(c.line) + " from " + base::join(c.from, " ") + "\n";
  }
  for (const auto& s : b.shared) {
    out += s.kind + " " + s.name + " [" + base::join(s.inside, ", ") + "] [" + base::join(s.outside, ", ") + "]" + (s.written_both ? " both write" : "") + "\n";
  }
  return out;
}

struct CProject : Code {
  CProject() {
    file("src/level.h", "#pragma once\nstruct Level { int n; };\nint level_of(const char* s, int n);\nint spare(void);\n");
    file("src/level.c",
           "// How hard the next round is. Nothing else.\n#include \"level.h\"\n#include \"util.h\"\nstatic int half(int n) { return n / 2; }\n"
           "int level_of(const char* s, int n) {\n  log_line(s);\n  return half(n);\n}\nint spare(void) { return 0; }\n");
    file("src/util.h", "#pragma once\nvoid log_line(const char* s);\n");
    file("src/util.c", "#include \"util.h\"\nvoid log_line(const char* s) { (void)s; }\n");
    file("src/main.c", "#include \"level.h\"\n#include \"util.h\"\nint main(void) {\n  log_line(\"go\");\n  return level_of(\"a\", 3);\n}\n");
    file("src/other.c", "#include \"level.h\"\nstatic int half(int n) { return n; }\nint twice(int n) { return half(level_of(\"x\", n)); }\n");
  }
};

}  // namespace

TEST_CASE("cut: the functions others call and those it calls, its header comes along (ADR 0124)") {
  const CProject c;
  const auto cut = c.cut({"src/level.c"});
  CHECK(cut.card.id == "level");
  CHECK(cut.added == std::vector<std::string>{"src/level.h: goes with src/level.c"});
  CHECK(text(cut.border) ==
        "in level level_of(char*, int) -> int src/level.c:5 from src/main.c src/other.c\n"
        "out code log_line(char*) src/util.c:2 from src/level.c\n");
  CHECK(c.apply(cut) == "");
  CHECK(c.card("level") ==
        "@block level\npurpose How hard the next round is\nkind    leaf\nthread  any\nfiles   src/level.c src/level.h\nborder  wanted\n"
        "fn      level_of(char*, int) -> int\ncall    code:log_line\n");
  const auto said = edit::to_text(cut);
  for (const char* part : {"level_of(char*, int) -> int", "src/main.c", "log_line", "goes with"}) CHECK_MESSAGE(base::contains(said, part), said);
}

TEST_CASE("cut: a function stands for its file, a header for its source, a folder for what is in it (ADR 0124)") {
  const CProject c;
  CHECK(base::join(c.cut({"level_of"}).card.file_list(), " ") == "src/level.c src/level.h");
  CHECK(base::join(c.cut({"src/util.h"}).card.file_list(), " ") == "src/util.c src/util.h");
  CHECK(base::join(c.cut({"util.c", "Level"}).card.file_list(), " ") == "src/level.c src/level.h src/util.c src/util.h");
  c.file("src/net/a.c", "int net_a(void) { return 1; }\n");
  c.file("src/net/deep/b.c", "int net_b(void) { return 1; }\n");
  const auto net = c.cut({"src/net/"});
  CHECK(net.card.id == "net");
  CHECK(base::join(net.card.file_list(), " ") == "src/net/a.c src/net/deep/b.c");
  CHECK(c.cut({"src/net"}, "wires").card.id == "wires");
  CHECK(c.cut({"level_of"}, "code").card.id == "code_2");
}

TEST_CASE("cut: what cannot be cut is refused with the reason (ADR 0124)") {
  const CProject c;
  c.file("libs/sdl/sdl.c", "int sdl_go(void) { return 0; }\n");
  c.file("blocks/foreign/block.ksl", "@block foreign\npurpose theirs\nkind    group\n");
  c.file("blocks/foreign/sdl/block.ksl", "@block foreign.sdl\npurpose theirs\nkind    leaf\nthread  any\nfiles   libs/sdl/\nbox     closed\n");
  const auto unknown = c.refused({"level_off"});
  CAPTURE(unknown);
  CHECK(unknown.starts_with("level_off: no file, folder or function of this name in code. Near: level_of, "));
  CHECK(std::ranges::count(unknown, ',') == 3);  // three names
  CHECK(c.refused({"libs/sdl/sdl.c"}) == "libs/sdl/sdl.c is the code of others (foreign.sdl), nobody cuts it");
  CHECK(c.refused({"libs/sdl"}) == "libs/sdl is the code of others (foreign.sdl), nobody cuts it");
  CHECK(c.refused({"half"}) == "half is defined in src/level.c and src/other.c: name the file");
  CHECK(c.refused({}) == "name the files, folders or functions to cut out");
  CHECK(c.apply(c.cut({"level_of"})) == "");
  CHECK(c.refused({"src/level.c"}) == "src/level.c is a file of level already");
  CHECK(c.refused({"level_of"}) == "level_of is in level already (src/level.c)");
  c.file("src/build/plan.c", "int plan(void) { return 0; }\n");
  c.file("src/level_test.c", "int main(void) { return 0; }\n");
  CHECK(c.refused({"src/build/plan.c"}) == "src/build/plan.c is in no block: src/build/ is left out: the name of a build folder");
  CHECK(c.refused({"src/level_test.c"}) == "src/level_test.c is in no block: tests are in no block");
  const Code whole;
  whole.file("blocks/code/block.ksl", "@block code\npurpose x\nkind    leaf\nthread  any\nfiles   a.c\n");
  whole.file("a.c", "int a;\n");
  CHECK(whole.refused({"a.c"}).starts_with("there is no box of uncut code here"));
}

TEST_CASE("cut: the card of a piece that called the box now calls the new piece (ADR 0124)") {
  const CProject c;
  CHECK(c.apply(c.cut({"level_of"})) == "");
  const auto util = c.cut({"log_line"});
  CHECK(text(util.border) == "in util log_line(char*) src/util.c:2 from src/level.c src/main.c\n");
  CHECK(c.apply(util) == "");
  CHECK(base::contains(c.card("level"), "call    util:log_line\n"));
  CHECK_FALSE(base::contains(c.card("level"), "code"));
}

TEST_CASE("cut: a type or a macro alone is a link without a call (ADR 0124)") {
  Code c;
  c.file("types.h", "#define SIZE 3\nstruct Point { int x; };\n");
  c.file("draw.c", "#include \"types.h\"\nint draw(struct Point p) { return p.x * SIZE; }\n");
  const auto cut = c.cut({"draw.c"});
  CHECK(text(cut.border) == "");
  CHECK(c.apply(cut) == "");
  CHECK(base::contains(c.card("draw"), "use     code\n"));
  CHECK(c.apply(c.cut({"types.h"})) == "");
  CHECK(base::contains(c.card("draw"), "use     types\n"));
  CHECK_FALSE(base::contains(c.card("draw"), "use     code\n"));
}

TEST_CASE("cut: Python, with a class and a call at the end of the file (ADR 0124)") {
  Code c("python");
  c.file("app.py", "from shop.cart import total, Cart\n\ndef go():\n    cart = Cart()\n    cart.lay_in(3)\n    return total(cart.items)\n\nprint(total([1]))\n");
  c.file("shop/cart.py",
         "\"\"\"What the customer has taken.\"\"\"\nfrom shop.price import price_of\n\ndef total(items):\n    return sum(price_of(i) for i in items)\n\n"
         "class Cart:\n    def __init__(self):\n        self.items = []\n    def lay_in(self, item):\n        self.items.append(item)\n\ndef unused():\n    return total([])\n");
  c.file("shop/price.py", "def price_of(item):\n    return item * 2\n\ndef total(x):\n    return x\n");
  const auto cut = c.cut({"shop/cart.py"});
  CHECK(text(cut.border) ==
        "in cart Cart shop/cart.py:7 from app.py\n"
        "in cart lay_in(any) shop/cart.py:10 from app.py\n"
        "in cart total(any) shop/cart.py:4 from app.py\n"
        "out code price_of(any) shop/price.py:1 from shop/cart.py\n");
  CHECK(c.apply(cut) == "");
  CHECK(base::contains(c.card("cart"), "purpose What the customer has taken\n"));
  CHECK(base::contains(c.card("cart"), "fn      total(any)\n"));
}

TEST_CASE("cut: the answer stays short however much crosses the border (ADR 0124)") {
  Code c;
  std::string piece, users;
  for (int i = 0; i < 200; ++i) {
    const auto n = std::to_string(i);
    piece += "int a_rather_long_name_of_a_function_" + n + "(int a, int b) { return other_" + n + "(a) + b; }\n";
    users += "int other_" + n + "(int a) { return a_rather_long_name_of_a_function_" + n + "(a, 1); }\n";
  }
  c.file("piece.c", piece);
  c.file("users.c", users);
  const auto cut = c.cut({"piece.c"});
  CHECK(cut.border.in.size() == 200);
  CHECK(cut.border.out.size() == 200);
  const auto said = edit::to_text(cut);
  CHECK(said.size() <= 4096);
  CHECK_MESSAGE(base::contains(said, " more"), said);
  CHECK(c.apply(cut) == "");
  CHECK(cut.card.calls.empty());  // a card with 200 lines says nothing: use code
  CHECK(base::contains(c.card("piece"), "use     code\n"));
}

TEST_CASE("cut: variables, the environment, files and callbacks are named at the border (ADR 0124)") {
  Code c;
  c.file("state.h", "extern int g_level;\nextern const int kMax;\ntypedef void (*Hook)(int);\nvoid on_event(Hook h);\n");
  c.file("state.c", "#include \"state.h\"\nint g_level = 1;\nconst int kMax = 9;\nstatic Hook g_hook;\nvoid on_event(Hook h) { g_hook = h; }\nvoid reset(void) { g_level = 0; }\n");
  c.file("audio.c",
         "#include \"state.h\"\n#include <stdlib.h>\nstatic int g_open;\nstatic void on_beep(int n) { g_open = n; }\n"
         "int audio_go(void) {\n  on_event(on_beep);\n  return g_level + kMax + (getenv(\"SOUND\") ? 1 : 0) + load(\"conf/app.ini\");\n}\n");
  c.file("main.c", "#include <stdlib.h>\nint main(void) { return getenv(\"SOUND\") == 0 && load(\"conf/app.ini\"); }\n");
  const auto cut = c.cut({"audio.c"});
  CHECK(text(cut.border) ==
        "out code on_event(Hook) state.c:5 from audio.c\n"
        "callback on_beep [on_beep] [on_event]\n"
        "env SOUND [audio_go] [main]\n"
        "file conf/app.ini [audio_go] [main]\n"
        "variable g_level [audio_go] [reset writes]\n");
  CHECK(c.apply(cut) == "");
  CHECK(base::contains(c.card("audio"), "note    shared without a call: callback on_beep, env SOUND, file conf/app.ini, variable g_level\n"));
}

TEST_CASE("cut: a function named beside a call is not handed to it, the tests of the old code are named (ADR 0124)") {
  Code c;
  c.file("sum.h", "int sum32(int a);\nint sum64(int a);\nextern int g_seed;\n");
  c.file("sum.c", "#include \"sum.h\"\nint g_seed;\nint sum32(int a) { return a + g_seed; }\nint sum64(int a) { g_seed = a; return a; }\n");
  c.file("err.h", "int is_bad(int code);\nvoid each(int (*f)(int));\n");
  c.file("err.c", "#include \"err.h\"\nint is_bad(int code) { return code < 0; }\nvoid each(int (*f)(int)) { f(1); }\n");
  c.file("main.c", "#include \"err.h\"\n#include \"sum.h\"\n#define BAD is_bad\nint main(void) {\n  each(is_bad);\n  return BAD(sum64(3));\n}\n");
  c.file("tests/sum_test.c", "#include \"../sum.h\"\nint main(void) {\n  g_seed = 4;\n  return sum32(1);\n}\n");
  const auto sum = c.cut({"sum.c"});
  CHECK(text(sum.border) == "in sum sum64(int) -> int sum.c:4 from main.c\n");
  CHECK(sum.tests == std::vector<std::string>{"tests/sum_test.c: sum32"});
  CHECK(text(c.cut({"main.c"}).border) ==
        "out code each(any) err.c:3 from main.c\n"
        "out code is_bad(int) -> int err.c:2 from main.c\n"
        "out code sum64(int) -> int sum.c:4 from main.c\n"
        "callback is_bad [main] [is_bad]\n");
}

TEST_CASE("cut: the file of a variable both sides write is taken along (ADR 0124)") {
  Code c;
  c.file("state.h", "extern int g_score;\n");
  c.file("state.c", "#include \"state.h\"\nint g_score = 0;\n");
  c.file("a.c", "#include \"state.h\"\nvoid hit(void) { g_score += 1; }\n");
  c.file("b.c", "#include \"state.h\"\nint show(void) { return g_score; }\n");
  c.file("state2.c", "#include \"state.h\"\nint unrelated(void) { return 1; }\n");
  // Only one side writes: nothing is taken along.
  CHECK(base::join(c.cut({"a.c"}).card.file_list(), " ") == "a.c");
  // Its own file writes it too, and that one comes.
  c.file("state.c", "#include \"state.h\"\nint g_score = 0;\nvoid clear(void) { g_score = 0; }\n");
  const auto cut = c.cut({"a.c"});
  CHECK(base::join(cut.card.file_list(), " ") == "a.c state.c state.h");
  CHECK(cut.added == std::vector<std::string>{"state.c: g_score is written by both sides", "state.h: goes with state.c"});
  CHECK(c.apply(cut) == "");
  // Two others write it: no piece of this size has a border.
  Code two;
  two.file("state.h", "extern int g_score;\n");
  two.file("state.c", "#include \"state.h\"\nint g_score = 0;\n");
  two.file("game/a.c", "#include \"../state.h\"\nvoid hit(void) { g_score += 1; }\n");
  two.file("game/b.c", "#include \"../state.h\"\nvoid miss(void) { g_score -= 1; }\n");
  CHECK(two.refused({"game/a.c"}) == "g_score is written on both sides of the border (inside: hit, outside: miss in game/b.c), no test could hold it there. Cut both together (game/a.c, game/b.c), or "
                                     "work inside code");
  CHECK(base::join(two.cut({"game/a.c", "game/b.c"}).card.file_list(), " ") == "game/a.c game/b.c");
}

TEST_CASE("cut: a variable of a module that Python hands on, the same name elsewhere is another one (ADR 0124)") {
  Code c("python");
  c.file("state.py", "cache = {}\nLIMIT = 3\n\ndef clear():\n    cache.clear()\n");
  c.file("a.py", "from state import cache, LIMIT\n\ndef put(k):\n    if k < LIMIT:\n        cache[k] = 1\n");
  c.file("b.py", "cache = {}\n\ndef keep(k):\n    cache[k] = 2\n");
  const auto cut = c.cut({"a.py"});
  CHECK(base::join(cut.card.file_list(), " ") == "a.py state.py");
  CHECK(text(cut.border) == "");
}

TEST_CASE("cut: Python calls a piece by the name its import gives it (ADR 0124)") {
  Code c("python");
  c.file("shop/__init__.py", "from .price import total as whole\n");
  c.file("shop/price.py", "level = 1\n\ndef total(items):\n    return sum(items) * level\n\ndef tax(x):\n    return x\n\ndef tip(x):\n    return x\n\ndef unused(x):\n    return x\n");
  c.file("a.py", "from shop import price\n\ndef go():\n    return price.total([1])\n");
  c.file("shop/b.py", "from . import price\n\ndef go_b():\n    price.level = 2\n");
  c.file("c.py", "import shop.price as pr\n\ndef go_c():\n    return pr.tax(3)\n");
  c.file("d.py", "from shop.price import (\n    tip as t,  # the tip\n    unused,\n)\n\ndef go_d():\n    return t(3)\n");
  c.file("e.py", "from shop import whole\n\nprint(whole([2]))\n");
  CHECK(text(c.cut({"shop/price.py"}).border) ==
        "in price tax(any) shop/price.py:6 from c.py\n"
        "in price tip(any) shop/price.py:9 from d.py\n"
        "in price total(any) shop/price.py:3 from a.py e.py\n"
        "variable level [total] [go_b writes]\n");
}

TEST_CASE("cut: JavaScript calls a piece by the name its import gives it (ADR 0124)") {
  Code c("javascript");
  c.file("src/price.js", "export function total(items) {\n  return items.length;\n}\nexport const tax = (x) => x * 2;\nexport default function round(x) {\n  return Math.round(x);\n}\n");
  c.file("src/index.js", "export { total as whole } from './price.js';\nexport * from './price.js';\n");
  c.file("src/a.js", "import * as P from './price.js';\n\nexport function a() {\n  return P.total([1]);\n}\n");
  c.file("src/b.js", "import near, { total as t } from './price.js';\n\nexport function b() {\n  return near(t([1]));\n}\n");
  c.file("src/c.js", "import { whole, tax } from './index.js';\n\nexport function c() {\n  return whole([tax(1)]);\n}\n");
  CHECK(text(c.cut({"src/price.js"}).border) ==
        "in price round(any) src/price.js:5 from src/b.js\n"
        "in price tax(any) src/price.js:4 from src/c.js\n"
        "in price total(any) src/price.js:1 from src/a.js src/b.js src/c.js\n");
  Code old("javascript");
  old.file("package.json", "{\"name\": \"root\", \"workspaces\": [\"packages/*\"]}\n");
  old.file("packages/core/package.json", "{\"name\": \"@acme/core\", \"main\": \"lib/core.js\"}\n");
  old.file("packages/core/lib/core.js", "exports.total = function (items) {\n  return items.length;\n};\nfunction tax(x) {\n  return x;\n}\nmodule.exports.tax = tax;\n");
  old.file("packages/app/main.js", "const core = require('@acme/core');\nconst { tax: vat } = require('../core/lib/core');\n\nfunction go() {\n  return vat(core.total([1]));\n}\ngo();\n");
  const auto cut = old.cut({"packages/core/lib/core.js"});
  CHECK(text(cut.border) ==
        "in core tax(any) packages/core/lib/core.js:4 from packages/app/main.js\n"
        "in core total(any) packages/core/lib/core.js:1 from packages/app/main.js\n");
  CHECK(old.apply(cut) == "");
  CHECK_MESSAGE(base::contains(old.card("core"), "note    others call these too: total\n"), old.card("core"));  // the facts know no function of this form
}

TEST_CASE("cut: C++ calls the methods of an object by what it was declared as (ADR 0124)") {
  Code c;
  c.file("ring.hpp", "#pragma once\nclass Ring {\n public:\n  explicit Ring(int n);\n  void push(int x);\n  int pop();\n  bool operator==(const Ring& o) const;\n private:\n  int n_;\n};\n");
  c.file("ring.cpp", "#include \"ring.hpp\"\nRing::Ring(int n) : n_(n) {}\nvoid Ring::push(int x) { n_ += x; }\nint Ring::pop() { return n_; }\nbool Ring::operator==(const Ring& o) const { return n_ == o.n_; }\n");
  c.file("game.hpp", "#pragma once\n#include \"ring.hpp\"\nclass Game {\n  Ring back_{1};\n public:\n  int step();\n};\n");
  c.file("game.cpp", "#include \"game.hpp\"\nint Game::step() { return back_.pop(); }\n");
  c.file("main.cpp", "#include <vector>\n#include \"ring.hpp\"\nint main() {\n  Ring q(3);\n  std::vector<int> v;\n  v.push(1);\n  Ring* p = &q;\n  p->push(2);\n  return 0;\n}\n");
  c.file("only.cpp", "#include <vector>\n#include \"ring.hpp\"\nint only(std::vector<int>& v) { return v.pop(); }\n");
  const auto cut = c.cut({"ring.cpp"});
  CHECK(text(cut.border) ==
        "in ring pop() -> int ring.cpp:4 from game.cpp\n"
        "in ring push(int) ring.cpp:3 from main.cpp\n");
  // What brings the piece in and calls nothing that could be told is named, and nobody says that it is not used.
  CHECK(cut.border.unclear == std::vector<std::string>{"game.hpp (Ring)", "only.cpp"});
  const auto said = edit::to_text(cut);
  CHECK_MESSAGE(base::contains(said, "others bring it in, and what they use of it could not be told: game.hpp (Ring), only.cpp\n"), said);
  CHECK(c.apply(cut) == "");
  CHECK_MESSAGE(base::contains(c.card("ring"), "note    brought in without a call that could be told: game.hpp (Ring), only.cpp\n"), c.card("ring"));
}

TEST_CASE("cut: it does not say that nobody calls a piece others bring in (ADR 0124)") {
  Code c("python");
  c.file("price.py", "def total(items):\n    return len(items)\n");
  c.file("a.py", "import price\n\nHOW = getattr(price, 'to' + 'tal')\n");
  auto said = edit::to_text(c.cut({"price.py"}));
  CHECK_MESSAGE(base::contains(said, "others bring it in, and what they use of it could not be told: a.py\n"), said);
  CHECK_FALSE(base::contains(said, "nobody"));
  c.file("a.py", "print(1)\n");
  said = edit::to_text(c.cut({"price.py"}));
  CHECK_MESSAGE(base::contains(said, "nobody outside brings it in or calls it by name\n"), said);
}

TEST_CASE("cut: a C function whose brace opens in both branches of an #if is a function of the piece") {
  const Code c;
  c.file("src/level.h", "#pragma once\nint level_of(int n);\nint spare(void);\n");
  c.file("src/level.c",
         "#include \"level.h\"\n#include \"util.h\"\nint level_of(int n) {\n#ifdef OLD_LEVELS\n  if (log_old(n)) {\n#else\n  if (log_new(n)) {\n#endif\n    n = n + 1;\n  }\n  return n;\n}\n"
         "int spare(void) { return 0; }\n");
  c.file("src/util.h", "#pragma once\nint log_old(int n);\nint log_new(int n);\n");
  c.file("src/util.c", "#include \"util.h\"\nint log_old(int n) { return n; }\nint log_new(int n) { return n; }\n");
  c.file("src/main.c", "#include \"level.h\"\nint main(void) { return level_of(3); }\n");
  const auto cut = c.cut({"level_of"});
  CHECK_MESSAGE(text(cut.border) == "in level level_of(int) -> int src/level.c:3 from src/main.c\nout code log_new(int) -> int src/util.c:3 from src/level.c\nout code log_old(int) -> int src/util.c:2 from src/level.c\n",
                text(cut.border));
}
