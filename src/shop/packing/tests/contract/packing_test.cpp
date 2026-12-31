// A block of a project becomes a node (docs/adr/0096).
#include "kk/shop/packing.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using kk::test::read;
using kk::test::write;

namespace {

const shop::Catalogue& shelf() {
  static const auto c = shop::open_shop({}, {});
  return c;
}

constexpr const char* kCard = R"(@block data.counter
purpose counts up to a limit
kind    leaf
thread  main
est     S
fn      add() -> bool
fn      value() -> int
inv     every add makes the number one larger
inv     the number never passes the limit
note    of the visitors of today
part    counter code=0123456789abcdef counter.py
give    counter.G1 computes(next_number) ev=Counter.add,Counter.value at=0123456789abcdef src=test kill=0.90
give    counter.G2 limits(next_number) ev=Counter.add at=0123456789abcdef
proof   counter.G1 "blocks/data/counter/tests/unit/test_counter.py::CounterTest::test_counter_G1_the_number_grows_by_one"
proof   counter.G2 "blocks/data/counter/tests/unit/test_counter.py::CounterTest::test_counter_G2_it_stops_at_the_limit"
)";
constexpr const char* kTests = "class CounterTest:\n    def test_counter_G1_the_number_grows_by_one(self):\n        pass\n\n    def test_counter_G2_it_stops_at_the_limit(self):\n        pass\n";

struct Project {
  explicit Project(const std::string& lang = "python") {
    write(dir / "project.ksl", "@project notes_app\nlang    " + lang + "\n");
    write(dir / "words.ksl", "@words notes_app\ntype    number \"how many\"\ntype    next_number is=number \"the number after this one\"\ntype    colour \"red or blue\"\n");
  }
  void counter(const std::string& card = kCard) const {
    write(dir / "blocks/data/block.ksl", "@block data\npurpose keeps things\nkind    group\n");
    write(dir / "blocks/data/counter/block.ksl", card);
    write(dir / "blocks/data/counter/counter.py", "class Counter:\n    def add(self): ...\n\n    def value(self): ...\n");
    write(dir / "blocks/data/counter/tests/unit/test_counter.py", kTests);
  }
  shop::Packed pack(const std::string& block = "data.counter", std::string_view as = {}) const {
    const auto p = shop::pack(dir.path(), block, folder.path(), shelf(), as);
    REQUIRE_MESSAGE(p, (p ? "" : p.error().str()));
    return *p;
  }
  std::string refusal(const std::string& block = "data.counter") const {
    const auto p = shop::pack(dir.path(), block, folder.path(), shelf());
    REQUIRE_FALSE(p);
    return p.error().message;
  }
  // The shop with what lies in the folder.
  [[nodiscard]] shop::Catalogue open() const {
    auto c = shop::open_shop({}, {});
    shop::add_folder(c, folder.path());
    REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
    return c;
  }
  test::TempDir dir{"packing"}, folder{"nodes"};
};

bool has(const std::vector<std::string>& lines, std::string_view part) { return base::contains(base::join(lines, "\n"), part); }

}  // namespace

TEST_CASE("pack: the card, the code, the tests and the words of a block") {
  const Project p;
  p.counter();
  const auto packed = p.pack();
  CHECK(packed.node == "counter");
  CHECK(base::join(packed.missing, "\n") == "");
  CHECK(packed.files == std::vector<std::string>{"counter/node.ksl", "counter/python/counter.py", "counter/python/tests/unit/test_counter.py", "words.ksl"});
  CHECK(read(p.folder / "counter/node.ksl") ==
        "@node counter\n"
        "group   own\n"
        "version 1\n"
        "\n"
        "@block counter\n"
        "purpose counts up to a limit\n"
        "kind    leaf\n"
        "thread  main\n"
        "est     S\n"
        "fn      add() -> bool\n"
        "fn      value() -> int\n"
        "inv     every add makes the number one larger\n"
        "inv     the number never passes the limit\n"
        "give    counter.G1 computes(next_number) ev=add,value\n"
        "give    counter.G2 limits(next_number) ev=add\n"
        "proof   counter.G1 \"the number grows by one\"\n"
        "proof   counter.G2 \"it stops at the limit\"\n");
  CHECK(read(p.folder / "counter/python/tests/unit/test_counter.py") == kTests);
  // The words it uses, with what they are kinds of. What the project says of its own words else stays there.
  CHECK(read(p.folder / "words.ksl") == "@words shop\ntype    number \"how many\"\ntype    next_number is=number \"the number after this one\"\n");
  const auto c = p.open();
  REQUIRE(c.find("counter") != nullptr);
  CHECK(base::join(shop::check_node(c, *c.find("counter")), "\n") == "");
}

TEST_CASE("pack: the folders of the project become those every node has") {
  const Project p("cpp\ndirs    blocks=src api=include impl=src tests=checks");
  write(p.dir / "src/ring/block.ksl",
        "@block ring\npurpose keeps the last numbers\nkind    leaf\nfn      put(n) -> void\nfn      last() -> int\ninv     what was put last comes back\n"
        "part    ring code=0123456789abcdef ring.cpp\ngive    ring.G1 computes(next_number) ev=Ring::put,Ring::last\nproof   ring.G1 \"ring/contract: ring.G1 it comes back\"\n");
  write(p.dir / "src/ring/include/ring.hpp", "#pragma once\n");
  write(p.dir / "src/ring/src/ring.cpp", "int x;\n");
  write(p.dir / "src/ring/checks/contract/ring_test.cpp", "TEST_CASE(\"ring.G1 it comes back\") {}\n");
  write(p.dir / "src/ring/mocks/ring_mock.hpp", "struct Mock {};\n");
  write(p.dir / "src/ring/src/new.cpp", "// karkas:skeleton\n");
  const auto packed = p.pack("ring");
  CHECK(packed.files == std::vector<std::string>{"ring/node.ksl", "ring/cpp/api/ring.hpp", "ring/cpp/impl/ring.cpp", "ring/cpp/tests/contract/ring_test.cpp", "words.ksl"});
  CHECK(base::join(packed.missing, "\n") == "");
  CHECK(base::contains(read(p.folder / "ring/node.ksl"), "give    ring.G1 computes(next_number) ev=put,last\nproof   ring.G1 \"it comes back\"\n"));
}

TEST_CASE("pack: under another name, with what is missing before others can believe it") {
  const Project p;
  p.counter(base::replace_all(base::replace_all(kCard, "::test_counter_G2_it_stops_at_the_limit", "::test_limit"), "purpose counts up to a limit", "purpose считает до предела"));
  const auto packed = p.pack("data.counter", "tally");
  CHECK(packed.node == "tally");
  CHECK(has(packed.missing, "python: no test \"test_counter_G2_test_limit\""));
  const auto text = read(p.folder / "tally/node.ksl");
  CHECK(base::contains(text, "@node tally\nru      считает до предела\n"));
  CHECK(base::contains(text, "@block tally\n"));
  CHECK(base::contains(text, "part    counter\n"));  // its tests name it
  CHECK(base::contains(shop::to_text(packed), "tally/node.ksl"));
  CHECK(base::contains(shop::to_text(packed), "missing: python: no test"));
}

TEST_CASE("pack: a word the shop knows with another meaning is not written over") {
  const Project p;
  p.counter();
  write(p.folder / "words.ksl", "@words ours\ntype    next_number \"a page\"\n");
  auto c = shop::open_shop({}, {});
  shop::add_folder(c, p.folder.path());
  const auto packed = shop::pack(p.dir.path(), "data.counter", p.folder.path(), c);
  REQUIRE(packed);
  CHECK(has(packed->missing, "next_number"));
  CHECK(base::contains(read(p.folder / "words.ksl"), "type    next_number \"a page\"\n"));
  CHECK(base::contains(read(p.folder / "words.ksl"), "type    number \"how many\"\n") == false);  // nothing leads to it any more
}

TEST_CASE("pack: what a function gives back goes with it, the notes of the project stay there (ADR 0125)") {
  const Project p;
  const auto with = [&](const std::string& notes) {
    p.counter(base::replace_all(base::replace_all(kCard, "fn      value() -> int\n", "fn      value() -> Count\nfn      set(limit) -> void\n"), "note    of the visitors of today\n", notes));
    std::filesystem::remove_all(p.folder.path());
    return p.pack();
  };
  CHECK(has(with("note    of the visitors of today\n").missing, "value gives Count: nobody says what is inside (note Count: { … })"));
  const auto packed = with("note    count: { number, since }: since is a time\nnote    limit: 0 = none\nnote    made with Counter(limit)\nnote    of the visitors of today\nnote    ask: the owner first\n");
  CHECK(base::join(packed.missing, "\n") == "");
  const auto card = read(p.folder / "counter/node.ksl");
  CHECK_MESSAGE(base::contains(card, "note    count: { number, since }: since is a time\nnote    limit: 0 = none\n"), card);
  for (const char* own : {"made with", "visitors", "the owner"}) CHECK_MESSAGE(!base::contains(card, own), own);
}

TEST_CASE("pack: what the code stands on goes with it (ADR 0103)") {
  const Project p;
  p.counter(base::replace_all(kCard, "est     S\n", "est     S\norigin  shop:passwords@1 lang=python base=argon2\n"));
  const auto packed = p.pack();
  CHECK(base::join(packed.missing, "\n") == "");
  CHECK(packed.files == std::vector<std::string>{"counter/node.ksl", "counter/python.argon2/counter.py", "counter/python.argon2/tests/unit/test_counter.py", "words.ksl"});
  const auto c = p.open();
  const auto& n = *c.find("counter");
  const auto& from = *shelf().find("passwords");
  CHECK(n.variants() == std::vector<std::string>{"python.argon2"});
  REQUIRE(n.stands_on("argon2") != nullptr);
  CHECK(n.stands_on("argon2")->name == from.stands_on("argon2")->name);
  CHECK(n.stands_on("argon2")->text == from.stands_on("argon2")->text);
  CHECK(n.stands_on("argon2")->ru == from.stands_on("argon2")->ru);
  CHECK(n.install.at("python.argon2") == std::vector<std::string>{"argon2-cffi 25.1.0 MIT import=argon2"});
  CHECK(base::join(shop::check_node(c, n), "\n") == "");
}

TEST_CASE("pack: what the code is linked with goes with it (ADR 0104)") {
  const test::TempDir nodes("linked");
  write(nodes / "lamp/node.ksl",
        "@node lamp\nru лампа\ngroup ours\nlink cpp SDL3 SDL3::SDL3\ninstall cpp SDL 3\n\n@block lamp\npurpose gives light\nkind leaf\nfn on()\ninv there is light\ngive lamp.G1 keeps(session) ev=on\nproof lamp.G1 \"light\"\n");
  write(nodes / "lamp/cpp/api/lamp.hpp", "#pragma once\nvoid on();\n");
  auto c = shop::open_shop({}, {});
  shop::add_folder(c, nodes.path());
  REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
  const Project p("cpp");
  write(p.dir / "blocks/lamp/block.ksl", "@block lamp\npurpose gives light\nkind    leaf\nthread  main\norigin  shop:lamp@1\nfn      on()\ninv     there is light\n");
  write(p.dir / "blocks/lamp/api/lamp.hpp", "#pragma once\nvoid on();\n");
  const auto packed = shop::pack(p.dir.path(), "lamp", p.folder.path(), c, "light");
  REQUIRE_MESSAGE(packed, (packed ? "" : packed.error().str()));
  const auto all = p.open();
  const auto& n = *all.find("light");
  REQUIRE(n.links.contains("cpp"));
  CHECK(n.links.at("cpp") == std::vector<shop::Link>{{"SDL3", {"SDL3::SDL3"}}});
  CHECK(n.install.at("cpp") == std::vector<std::string>{"SDL 3"});
}

TEST_CASE("pack: a base the shop does not know is code of its own (ADR 0103)") {
  const Project p;
  p.counter(base::replace_all(kCard, "est     S\n", "est     S\norigin  shop:passwords@1 lang=python base=punched_cards\n"));
  CHECK(p.pack().files.at(1) == "counter/python/counter.py");
}

TEST_CASE("pack: what cannot be a node is refused") {
  const Project p;
  CHECK(base::contains(p.refusal(), "no block 'data.counter'"));
  p.counter();
  CHECK(base::contains(p.refusal("data"), "group"));
  p.counter(base::replace_all(kCard, "inv     every", "call    data.other:x\ninv     every"));
  write(p.dir / "blocks/data/other/block.ksl", "@block data.other\npurpose does more\nkind    leaf\nfn      x() -> int\n");
  CHECK(base::contains(p.refusal(), "links"));
  p.counter(std::string(kCard) + "part    more code=0123456789abcdef more.py\n");
  CHECK(base::contains(p.refusal(), "several parts"));
  p.counter(base::replace_all(kCard, "fn      value() -> int\n", "out     numbers int\n"));
  CHECK(base::contains(p.refusal(), "ports"));
  p.counter(base::replace_all(kCard, "kind    leaf", "kind    tree"));
  CHECK(base::contains(p.refusal(), "blocks/data/counter/block.ksl:3"));  // its card cannot be read
  p.counter(base::replace_all(kCard, "est     S\n", "est     S\nfiles   src/counter.py\n"));
  CHECK(base::contains(p.refusal(), "imported"));
  p.counter();
  std::filesystem::remove(p.dir / "blocks/data/counter/counter.py");
  CHECK(base::contains(p.refusal(), "no code"));
  p.counter();
  (void)p.pack();
  CHECK(base::contains(p.refusal(), "has a node counter already"));
  // The name leads to a folder: nothing is written beside the nodes.
  const auto beside = shop::pack(p.dir.path(), "data.counter", p.folder.path() / "nodes", shelf(), "../beside");
  REQUIRE_FALSE(beside);
  CHECK(base::contains(beside.error().message, "'../beside' is no name of a node"));
  CHECK_FALSE(std::filesystem::exists(p.folder.path() / "beside"));

  const Project page("html css javascript");
  page.counter();
  write(page.dir / "blocks/data/counter/counter.js", "const counter = {};\n");
  CHECK(base::contains(page.refusal(), "page"));
}
