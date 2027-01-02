// The nodes of the shop as data (docs/adr/0096).
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/claim.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/test/support.hpp"

namespace fs = std::filesystem;
using namespace kk;

namespace {

std::string list(const std::vector<std::string>& v) { return base::join(v, "\n"); }

std::vector<std::string> names(const std::vector<const shop::Node*>& nodes) {
  std::vector<std::string> out;
  for (const auto* n : nodes) out.push_back(n->id);
  return out;
}

bool has(const std::vector<std::string>& v, std::string_view part) {
  return std::ranges::any_of(v, [&](const std::string& s) { return base::contains(s, part); });
}

// A node of our own: one guarantee, in Python.
constexpr const char* kCounter = R"(@node counter
ru      считает
find    count tally счётчик
group   ours
version 3
G1      число растёт на один
checked python code=0123456789abcdef all=0.95 G1=0.90

@block counter
purpose counts
kind    leaf
fn      next() -> int
inv     every number is one more than the last
give    counter.G1 computes(next_number) ev=next
proof   counter.G1 "numbers grow by one"
)";
constexpr const char* kCounterTest = "def test_counter_G1_numbers_grow_by_one():\n    pass\n";

struct Folder {
  test::TempDir dir;
  void file(const std::string& path, const std::string& text) const { REQUIRE(base::write_file(dir.path() / path, text)); }
  void counter() const {
    file("words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
    file("counter/node.ksl", kCounter);
    file("counter/python/counter.py", "def next(): ...\n");
    file("counter/python/tests/unit/test_counter.py", kCounterTest);
  }
};

}  // namespace

TEST_CASE("shop: no block comes with the program, only the words and the types (ADR 0116)") {
  const auto c = shop::dictionary();
  CHECK_MESSAGE(c.problems.empty(), list(c.problems));
  CHECK(c.nodes.empty());
  CHECK(c.type("point_down") != nullptr);
  CHECK_FALSE(c.words.own().words.empty());
  // A computer that never brought the library: nothing is there, and that is no fault.
  const test::TempDir home;
  const test::Env there("KARKAS_LIBRARY", (home / "library").string());
  const auto bare = shop::open_shop({}, {});
  CHECK(bare.nodes.empty());
  CHECK_MESSAGE(bare.problems.empty(), list(bare.problems));
}

TEST_CASE("shop: every node of Karkas is whole") {
  const auto c = shop::open_shop({}, {});
  CHECK_MESSAGE(c.problems.empty(), list(c.problems));
  CHECK(std::ranges::count_if(c.nodes, [](const auto& n) { return n.block.has_value(); }) >= 28);
  CHECK(std::ranges::count_if(c.nodes, [](const auto& n) { return !n.block; }) == 4);
  for (const auto& n : c.nodes) {
    CAPTURE(n.id);
    const auto wrong = shop::check_node(c, n);
    CHECK_MESSAGE(wrong.empty(), list(wrong));
    CHECK_FALSE(n.ru.empty());
    CHECK_FALSE(n.purpose.empty());
    CHECK(n.online);
    if (n.block) CHECK(n.gives_ru.size() == n.block->gives.size());
  }
}

TEST_CASE("shop: every node of Karkas was measured as it is now, and its tests vouch for each of its guarantees") {
  const auto c = shop::open_shop({}, {});
  for (const auto& n : c.nodes) {
    for (const auto& variant : n.variants()) {
      INFO("when its code or its tests changed: karkas shop --folder templates/shop verify " << n.id << " --write, here " << variant);
      const auto all = n.noticed(variant);
      CHECK(all >= project::kAllEnough);
      for (const auto& g : n.block->gives) {
        CAPTURE(g.id);
        CHECK(project::tests_vouch(n.kill(variant, g.id), all));
      }
    }
  }
}

TEST_CASE("shop: a node as it is read") {
  const auto c = shop::open_shop({}, {});
  const auto* cache = c.find("cache");
  REQUIRE(cache != nullptr);
  REQUIRE(cache->block);
  CHECK(cache->block->id == "cache");
  CHECK(cache->purpose == cache->block->purpose.value);
  CHECK(cache->languages() == std::vector<std::string>{"cpp", "javascript", "python"});
  const auto cpp = cache->files_of("cpp");
  REQUIRE(cpp.contains("api/cache.hpp"));
  CHECK(cpp.contains("impl/cache.cpp"));
  CHECK(cpp.contains("tests/contract/cache_test.cpp"));
  CHECK(cpp.at("api/cache.hpp").starts_with("#pragma once"));
  CHECK(cache->files_of("rust").empty());
  CHECK(cache->group == "data");
  CHECK(cache->version >= 1);
  const auto* kit = c.find("web_service");
  REQUIRE(kit != nullptr);
  CHECK_FALSE(kit->block);
  CHECK(kit->languages().empty());
  CHECK(c.find("nothing") == nullptr);
}

TEST_CASE("shop: a folder of our own nodes stands beside the others and may replace one") {
  Folder f;
  f.counter();
  auto c = shop::open_shop({}, {});
  const auto before = c.nodes.size();
  shop::add_folder(c, f.dir.path());
  CHECK_MESSAGE(c.problems.empty(), list(c.problems));
  CHECK(c.nodes.size() == before + 1);
  const auto* n = c.find("counter");
  REQUIRE(n != nullptr);
  CHECK(n->version == 3);
  CHECK(n->folder == f.dir.path().generic_string());
  CHECK(n->find == std::vector<std::string>{"count", "tally", "счётчик"});
  CHECK(n->gives_ru.at(1) == "число растёт на один");
  CHECK(list(shop::check_node(c, *n)) == "");
  CHECK(std::ranges::is_sorted(c.nodes, {}, &shop::Node::id));

  f.file("cache/node.ksl", base::replace_all(kCounter, "counter", "cache"));
  shop::add_folder(c, f.dir.path());
  CHECK(c.nodes.size() == before + 1);
  CHECK(c.find("cache")->purpose == "counts");
}

TEST_CASE("shop: what was measured counts for the files it was measured on") {
  Folder f;
  auto node = [&] {
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
    return *c.find("counter");
  };
  auto kill = [&](std::string_view language = "python", int guarantee = 1) { return node().kill(language, guarantee); };
  f.counter();
  CHECK(kill() == -1);  // another hash than that of these files
  CHECK(node().noticed("python") == -1);
  const auto now = node().hash("python");
  CHECK(now.size() == 16);
  f.file("counter/node.ksl", base::replace_all(kCounter, "0123456789abcdef", now));
  CHECK(kill() == doctest::Approx(0.9));
  CHECK(kill("python", 2) == -1);
  CHECK(kill("cpp", 1) == -1);
  CHECK(node().noticed("python") == doctest::Approx(0.95));
  CHECK(node().noticed("cpp") == -1);
  f.file("counter/python/counter.py", "def next(): ...\r\n");  // the line ends of Windows
  CHECK(kill() == doctest::Approx(0.9));
  f.file("counter/python/counter.py", "def next(): return 1\n");
  CHECK(kill() == -1);
  f.file("counter/python/counter.py", "def next(): ...\n");
  f.file("counter/python/tests/unit/test_counter.py", std::string(kCounterTest) + "\n");
  CHECK(kill() == -1);
}

TEST_CASE("shop: one node written in several ways, each held to the tests of its language (ADR 0103)") {
  Folder f;
  f.counter();
  auto card = [&](const std::string& more) { f.file("counter/node.ksl", base::replace_all(kCounter, "version 3\n", "version 3\n" + more)); };
  const std::string sqlite = "base    sqlite SQLite: kept in one file, for ever\nbase_ru sqlite SQLite: хранится в одном файле\ninstall python.sqlite Python 3.10, or newer\n";
  card(sqlite);
  f.file("counter/python.sqlite/counter.py", "import sqlite3\n\n\ndef next(): ...\n");
  f.file("counter/python.sqlite/tests/unit/test_counter_kept.py", "def test_kept():\n    pass\n");
  auto shelf = [&] {
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
    return c;
  };
  auto wrong = [&] {
    const auto c = shelf();
    return list(shop::check_node(c, *c.find("counter")));
  };
  auto node = [&] { return *shelf().find("counter"); };
  CHECK(shop::language_of("python.sqlite") == "python");
  CHECK(shop::language_of("python") == "python");
  CHECK(shop::base_of("python.sqlite") == "sqlite");
  CHECK(shop::base_of("python") == "");
  const auto n = node();
  CHECK(wrong() == "");
  CHECK(n.languages() == std::vector<std::string>{"python"});
  CHECK(n.variants() == std::vector<std::string>{"python", "python.sqlite"});
  REQUIRE(n.stands_on("sqlite") != nullptr);
  CHECK(n.stands_on("sqlite")->name == "SQLite");
  CHECK(n.stands_on("sqlite")->text == "kept in one file, for ever");
  CHECK(n.stands_on("sqlite")->ru == "хранится в одном файле");
  CHECK(n.stands_on("redis") == nullptr);
  CHECK(n.install.at("python.sqlite") == std::vector<std::string>{"Python 3.10, or newer"});
  const auto files = n.files_of("python.sqlite");
  CHECK(files.size() == 3);
  CHECK(files.at("counter.py").starts_with("import sqlite3"));
  CHECK(files.at("tests/unit/test_counter.py") == kCounterTest);
  CHECK(files.contains("tests/unit/test_counter_kept.py"));
  CHECK(n.files_of("python").size() == 2);
  CHECK(n.files_of("python.redis").empty());
  // Each is measured for itself, and a test they share counts for both.
  card(sqlite + "checked python.sqlite code=" + n.hash("python.sqlite") + " all=0.85 G1=0.80\n");
  CHECK(node().noticed("python.sqlite") == doctest::Approx(0.85));
  CHECK(node().kill("python.sqlite", 1) == doctest::Approx(0.8));
  CHECK(node().noticed("python") == -1);
  f.file("counter/python/tests/unit/test_counter.py", std::string(kCounterTest) + "\n");
  CHECK(node().noticed("python.sqlite") == -1);
  // One that needs another test brings its own in the place of the shared one.
  f.file("counter/python.sqlite/tests/unit/test_counter.py", "def test_other():\n    pass\n");
  CHECK(wrong() == "python.sqlite: no test \"test_counter_G1_numbers_grow_by_one\"");
  f.file("counter/python.sqlite/tests/unit/test_counter.py", kCounterTest);
  CHECK(wrong() == "");
  // It is found by what it stands on.
  CHECK(names(shop::find_words(shelf(), "sqlite")) == std::vector<std::string>{"counter"});
  CHECK(names(shop::find_words(shelf(), "хранить в файле")) == std::vector<std::string>{"counter"});

  // Somebody else than the author of the node may have written it.
  card(sqlite + "variant python.sqlite by ann\n");
  CHECK(wrong() == "");
  CHECK(node().writers == std::map<std::string, std::string>{{"python.sqlite", "ann"}});
  card(sqlite + "variant rust by ann\n");
  CHECK(wrong() == "the card says ann wrote rust, which is no variant of it");
  card(sqlite + "base    redis Redis: on a server\n");
  CHECK(wrong() == "no code stands on redis");
  card(sqlite + "install python.redis redis 7.0.1 MIT\n");
  CHECK(wrong() == "install names python.redis, which is no variant of it");
  card("base_ru sqlite SQLite: в файле\n");
  CHECK(wrong() == "what sqlite means for the node is not said in English (base)");
  card("");
  CHECK(wrong() == "python.sqlite: no line base says what sqlite is");
  for (const char* broken : {"base sqlite\n", "base sqlite SQLite\n", "base SQLite SQLite: x\n", "base sqlite : x\n", "install python.sqlite\n", "variant python.sqlite\n", "variant python.sqlite by\n", "variant python.sqlite from ann\n"}) {
    CAPTURE(broken);
    card(broken);
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    REQUIRE(c.problems.size() == 1);
    CHECK(base::contains(c.problems[0], "expected: "));
  }
}

TEST_CASE("shop: the folders a project names in its settings") {
  Folder f;
  f.counter();
  test::TempDir project;
  CHECK(shop::open_shop(project.path()).find("counter") == nullptr);  // no settings, no folders
  test::write(project / "karkas.toml", "[shop]\nfolders = [\"" + f.dir.path().generic_string() + "\"]\n");
  const auto c = shop::open_shop(project.path());
  CHECK_MESSAGE(c.problems.empty(), list(c.problems));
  CHECK(c.find("counter") != nullptr);
  CHECK(c.find("cache") != nullptr);
  test::write(project / "karkas.toml", "[shop\n");
  const auto broken = shop::open_shop(project.path());
  CHECK(broken.find("cache") != nullptr);
  CHECK(broken.problems.size() == 1);
}

TEST_CASE("shop: a newer block from the internet takes the place of the one that was there, an older one does not") {
  const Folder store, ours;
  store.file("blocks/words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
  store.file("blocks/counter/node.ksl", kCounter);
  store.file("blocks/counter/python/counter.py", "def next(): return 3\n");
  shop::Catalogue c;
  shop::add_library(c, store.dir.path());
  REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
  CHECK(c.find("counter")->online);
  CHECK(c.find("counter")->card == kCounter);
  CHECK(c.problems.empty());

  const auto with = [&](const std::string& version) {
    ours.counter();
    ours.file("counter/node.ksl", base::replace_all(kCounter, "version 3", "version " + version));
    shop::Catalogue x;
    shop::add_folder(x, ours.dir.path());
    shop::add_library(x, store.dir.path());
    REQUIRE(x.nodes.size() == 1);
    return std::pair(x.nodes.front().version, x.nodes.front().online);
  };
  CHECK(with("2") == std::pair(3, true));
  CHECK(with("3") == std::pair(3, false));  // the same one: nothing to replace
  CHECK(with("4") == std::pair(4, false));
}

TEST_CASE("shop: a withdrawn version is not offered, whoever brought it, and it is said why") {
  const Folder store, ours;
  ours.counter();
  store.file("library.json", R"({"serial": 4, "withdrawn": [{"id": "counter", "version": 3, "why": "it loses a number"}]})");
  shop::Catalogue c;
  shop::add_folder(c, ours.dir.path());
  shop::add_library(c, store.dir.path());
  CHECK(c.find("counter") == nullptr);
  CHECK(c.withdrawn == std::vector<shop::Withdrawn>{{"counter", 3, "it loses a number"}});
  const auto named = shop::node_named(c, "counter");
  REQUIRE_FALSE(named);
  CHECK(base::contains(named.error().message, "it loses a number"));

  ours.file("counter/node.ksl", base::replace_all(kCounter, "version 3", "version 4"));
  shop::Catalogue next;
  shop::add_folder(next, ours.dir.path());
  shop::add_library(next, store.dir.path());
  CHECK(next.find("counter") != nullptr);
}

TEST_CASE("shop: a computer nothing was brought to has the nodes of Karkas, and no word is lost of it") {
  shop::Catalogue c;
  shop::add_library(c, test::TempDir("none").path() / "nowhere");
  CHECK(c.nodes.empty());
  CHECK(c.problems.empty());
  const Folder broken;
  broken.file("library.json", "{ not json");
  shop::add_library(c, broken.dir.path());
  CHECK(has(c.problems, "library.json"));
}

TEST_CASE("shop: a project opens its shop with the blocks from the internet, its own folder has the last word") {
  const Folder store, project;
  store.file("blocks/words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
  store.file("blocks/counter/node.ksl", kCounter);
  store.file("blocks/counter/python/counter.py", "def next(): return 3\n");
  const test::Env there("KARKAS_LIBRARY", store.dir.path().string());
  CHECK(shop::library_store() == store.dir.path());
  const auto c = shop::open_shop(project.dir.path());
  REQUIRE(c.find("counter") != nullptr);
  CHECK(c.find("counter")->online);

  project.file("karkas.toml", "[shop]\nfolders = [\"nodes\"]\n");
  project.file("nodes/words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
  project.file("nodes/counter/node.ksl", base::replace_all(kCounter, "version 3", "version 1"));
  const auto own = shop::open_shop(project.dir.path());
  REQUIRE(own.find("counter") != nullptr);
  CHECK(own.find("counter")->version == 1);
}

TEST_CASE("shop: a node with the line ends of Windows") {
  Folder f;
  f.file("counter/node.ksl", base::replace_all(kCounter, "\n", "\r\n"));
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  REQUIRE(c.find("counter") != nullptr);
  CHECK(c.find("counter")->purpose == "counts");
}

TEST_CASE("shop: a broken node hides no other one") {
  Folder f;
  f.counter();
  f.file("a/node.ksl", "@node a\nru \"open\n");
  f.file("b/node.ksl", "@node other\nru x\n");
  f.file("c/node.ksl", "@node c\nversion many\n\n@block c\nkind leaf\n");
  f.file("d/node.ksl", "@node d\n\n@block e\nkind leaf\n");
  f.file("e/node.ksl", "@node e\nru nothing in it\n");
  f.file("f/node.ksl", "@ticket T-0001\n");
  f.file("g/node.ksl", "@node g\ncolour red\n\n@block g\nkind leaf\n");
  f.file("no_node/readme.txt", "x");
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  CHECK(c.nodes.size() == 1);
  CHECK(c.find("counter") != nullptr);
  REQUIRE(c.problems.size() == 7);
  CHECK(base::contains(c.problems[0], "a/node.ksl:2"));
  CHECK(base::contains(c.problems[1], "b/node.ksl"));
  CHECK(base::contains(c.problems[1], "'other'"));
  CHECK(base::contains(c.problems[2], "version"));
  CHECK(base::contains(c.problems[3], "'e'"));
  CHECK(base::contains(c.problems[4], "neither a block nor a line take"));
  CHECK(base::contains(c.problems[5], "@node"));
  CHECK(base::contains(c.problems[6], "'colour'"));
  c.problems.clear();
  shop::add_folder(c, f.dir.path() / "nowhere");
  REQUIRE(c.problems.size() == 1);
  CHECK(base::contains(c.problems[0], "nowhere"));
}

TEST_CASE("shop: what is missing in a node is said") {
  Folder f;
  f.counter();
  auto wrong = [&](std::string_view from, std::string_view to) {
    auto text = base::replace_all(kCounter, from, to);
    REQUIRE(text != kCounter);
    f.file("counter/node.ksl", text);
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
    return shop::check_node(c, *c.find("counter"));
  };
  CHECK(has(wrong("computes(next_number)", "computes(number)"), "number"));
  CHECK(has(wrong("proof   counter.G1 \"numbers grow by one\"\n", ""), "counter.G1 has no case"));
  CHECK(has(wrong("inv     every number is one more than the last\n", ""), "1 guarantee, 0 inv lines"));
  CHECK(has(wrong("numbers grow by one", "numbers fall"), "python: no test \"test_counter_G1_numbers_fall\""));
  CHECK(has(wrong("ev=next", "ev=previous"), "previous"));
  CHECK(has(wrong("counter.G1", "counter.G2"), "counter.G2 stands where G1"));
  CHECK(has(wrong("group   ours\n", "group   ours\ntake    sums\n"), "takes sums, which is no node"));
  CHECK(has(wrong("group   ours\n", "group   ours\ntake    counter\n"), "takes itself"));
  CHECK(has(wrong("fn      next() -> int\n", "fn      next() -> int\nuse     base\n"), "links"));
  // What a card of the project would be warned of.
  CHECK(has(wrong("purpose counts", "purpose counts " + std::string(100, 'x')), "W04"));
  CHECK(has(wrong("fn      next() -> int\n", "fn      next() -> int\nfn      next(int)\n"), "E07"));

  f.counter();
  f.file("counter/python/api/counter.hpp", "x");
  f.file("counter/klingon/counter.kl", "x");
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  const auto all = shop::check_node(c, *c.find("counter"));
  CHECK(has(all, "klingon"));
}

TEST_CASE("shop: a kit has an example and no other code (ADR 0127)") {
  Folder f;
  f.counter();
  f.file("pair/node.ksl", "@node pair\nru набор\ngroup kit\ntake counter\n");
  const auto said = [&f] {
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    return list(shop::check_node(c, *c.find("pair")));
  };
  f.file("pair/about.md", "# pair\n");
  f.file("pair/python/example/main.py", "import counter\n");
  f.file("pair/python/example/more/data.txt", "1\n");
  CHECK(said() == "");
  for (const char* path : {"pair/python/pair.py", "pair/python/tests/unit/test_pair.py", "pair/klingon/example/main.kl", "pair/python.sqlite/example/main.py", "pair/notes.txt"}) {
    f.file(path, "x");
    CHECK_MESSAGE(said() == "pair has files and no block", path);
    REQUIRE(std::filesystem::remove(f.dir.path() / path));
  }
}

TEST_CASE("shop: a node in C++ has a source file, a block without one would wait for its worker (ADR 0106)") {
  Folder f;
  f.counter();
  f.file("counter/cpp/api/counter.hpp", "#pragma once\ntemplate <class T>\nT next(T n) { return n + 1; }\n");
  f.file("counter/cpp/tests/contract/counter_test.cpp", "TEST_CASE(\"counter.G1 numbers grow by one\") {}\n");
  const auto lacks = [&f] {
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
    return list(shop::check_node(c, *c.find("counter")));
  };
  CHECK(has({lacks()}, "cpp: no file in impl/"));
  f.file("counter/cpp/impl/counter.cpp", "#include \"counter.hpp\"\n");
  CHECK(lacks() == "");
}

TEST_CASE("shop: a node says who made it, its modes, its rights and what it leaves to others") {
  Folder f;
  f.counter();
  f.file("counter/node.ksl", base::replace_all(kCounter, "group   ours\n",
                                               "group   ours\nby      ivan\nmode    slow one at a time\nmode    fast by tens\nmode_ru fast десятками\n"
                                               "right   files it remembers the last number\nright_ru files помнит последнее число\nnot     prints nothing\nnot_ru  ничего не печатает\nnot     is not for several threads\n"));
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
  const auto& n = *c.find("counter");
  CHECK(n.author == "ivan");
  CHECK(n.full_name() == "ivan/counter");
  REQUIRE(n.modes.size() == 2);
  CHECK(n.modes[0].id == "slow");
  CHECK(n.modes[0].text == "one at a time");
  CHECK(n.modes[1].ru == "десятками");
  REQUIRE(n.rights.size() == 1);
  CHECK(n.rights[0].kind == "files");
  CHECK(n.rights[0].why == "it remembers the last number");
  CHECK(n.rights[0].ru == "помнит последнее число");
  REQUIRE(n.limits.size() == 2);
  CHECK(n.limits[0].text == "prints nothing");
  CHECK(n.limits[0].ru == "ничего не печатает");
  CHECK(n.limits[1].text == "is not for several threads");
  CHECK(n.limits[1].ru.empty());
  CHECK(list(shop::check_node(c, n)) == "");
  CHECK(shop::open_shop({}, {}).find("cache")->full_name() == "karkas/cache");
  Folder own;
  own.counter();  // nobody is named in a folder of one's own
  shop::Catalogue mine;
  shop::add_folder(mine, own.dir.path());
  REQUIRE(mine.find("counter") != nullptr);
  CHECK(mine.find("counter")->full_name() == "counter");
}

TEST_CASE("shop: a line of a node that makes no sense is an error with its place") {
  const auto problem = [](const std::string& line) {
    Folder f;
    f.counter();
    f.file("counter/node.ksl", base::replace_all(kCounter, "group   ours\n", "group   ours\n" + line + "\n"));
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    CHECK(c.find("counter") == nullptr);
    return list(c.problems);
  };
  CHECK(base::contains(problem("right   moon it flies there"), "net, files, process, env"));
  CHECK(base::contains(problem("right   net"), "expected: right"));
  CHECK(base::contains(problem("mode    slow"), "expected: mode"));
  CHECK(base::contains(problem("mode_ru slow медленно"), "slow"));
  CHECK(base::contains(problem("mode    slow one\nmode    slow two"), "twice"));
  CHECK(base::contains(problem("not_ru  ничего"), "no line not before it"));
  CHECK(base::contains(problem("right_ru files помнит"), "no line right files before it"));
  CHECK(base::contains(problem("by      Ivan/Petrov"), "expected: by"));
  CHECK(base::contains(problem("take    sums@none"), "sums@none"));
  CHECK(base::contains(problem("link    python requests requests"), "install"));
  CHECK(base::contains(problem("link    cpp SDL3"), "expected: link"));
  // What stands there gets into the build of a project.
  CHECK(base::contains(problem("link    cpp SDL3) SDL3::SDL3"), "expected: link"));
  CHECK(base::contains(problem("link    cpp SDL3 ${x}"), "expected: link"));
  CHECK(base::contains(problem("link    cpp SDL3 $<1:x>"), "expected: link"));
  CHECK(base::contains(problem("link    cpp ../SDL3 SDL3::SDL3"), "expected: link"));
}

TEST_CASE("shop: a node in C++ names the libraries it is linked with") {
  Folder f;
  f.counter();
  f.file("counter/node.ksl", base::replace_all(kCounter, "group   ours\n", "group   ours\nlink    cpp SDL3 SDL3::SDL3\nlink    cpp.glm glm glm::glm glm::glm-header-only\n"));
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
  const auto& links = c.find("counter")->links;
  REQUIRE(links.size() == 2);
  CHECK(links.at("cpp") == std::vector<shop::Link>{{"SDL3", {"SDL3::SDL3"}}});
  CHECK(links.at("cpp.glm") == std::vector<shop::Link>{{"glm", {"glm::glm", "glm::glm-header-only"}}});
}

TEST_CASE("shop: a node names the version of what it takes") {
  Folder f;
  f.counter();
  for (const char* id : {"sums", "means"}) {
    f.file(std::string(id) + "/node.ksl", base::replace_all(kCounter, "counter", id));
    f.file(std::string(id) + "/python/x.py", "def next(): ...\n");
    f.file(std::string(id) + "/python/tests/unit/test_x.py", base::replace_all(kCounterTest, "counter", id));
  }
  const auto taking = [&](const std::string& what) {
    f.file("counter/node.ksl", base::replace_all(kCounter, "group   ours\n", "group   ours\ntake    " + what + "\n"));
    shop::Catalogue c;
    shop::add_folder(c, f.dir.path());
    REQUIRE_MESSAGE(c.find("counter") != nullptr, list(c.problems));
    CHECK(c.find("counter")->takes == std::vector<std::string>{"sums", "means"});
    return list(shop::check_node(c, *c.find("counter")));
  };
  CHECK(taking("sums@3 means") == "");
  CHECK(taking("sums@2 means@1") == "");
  CHECK(base::contains(taking("sums@4 means"), "counter takes sums@4, here is version 3"));
}

TEST_CASE("shop: the example and the description of a node are no code a project gets") {
  Folder f;
  f.counter();
  shop::Catalogue before;
  shop::add_folder(before, f.dir.path());
  f.file("counter/about.md", "# counter\n");
  f.file("counter/about.ru.md", "# счётчик\n");
  f.file("counter/python/example/main.py", "import counter\n");
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  const auto& n = *c.find("counter");
  CHECK(n.about(false) == "# counter\n");
  CHECK(n.about(true) == "# счётчик\n");
  CHECK(before.find("counter")->about(true).empty());
  CHECK(n.example("python") == std::map<std::string, std::string>{{"main.py", "import counter\n"}});
  CHECK(n.example("cpp").empty());
  CHECK_FALSE(n.files_of("python").contains("example/main.py"));
  CHECK(n.hash("python") == before.find("counter")->hash("python"));  // what was measured stays measured
  CHECK(n.variants() == std::vector<std::string>{"python"});
  CHECK(list(shop::check_node(c, n)) == "");
}

TEST_CASE("shop: a case has the name a test of its language has") {
  project::Proof p;
  p.part = "cache";
  p.id = 1;
  p.test = "a put begins the time anew, twice";
  CHECK(shop::case_name("cpp", p) == "cache.G1 a put begins the time anew, twice");
  CHECK(shop::case_name("javascript", p) == "cache.G1 a put begins the time anew, twice");
  CHECK(shop::case_name("python", p) == "test_cache_G1_a_put_begins_the_time_anew_twice");
}

TEST_CASE("shop: what a node takes comes before it and once") {
  const auto c = shop::open_shop({}, {});
  CHECK(names(shop::with_taken(c, *c.find("cache"))) == std::vector<std::string>{"cache"});
  const auto login = names(shop::with_taken(c, *c.find("login")));
  CHECK(login == std::vector<std::string>{"passwords", "sessions", "rate_limiter", "login"});
  const auto kit = names(shop::with_taken(c, *c.find("web_service")));
  CHECK(std::ranges::count(kit, "sessions") == 1);
  CHECK(std::ranges::count(kit, "web_service") == 0);
  CHECK(std::ranges::find(kit, "sessions") < std::ranges::find(kit, "login"));
}

TEST_CASE("shop: nodes are found by the words of people") {
  const auto c = shop::open_shop({}, {});
  auto first = [&](std::string_view words) {
    const auto found = shop::find_words(c, words);
    return found.empty() ? std::string() : found[0]->id;
  };
  CHECK(first("cache") == "cache");
  CHECK(first("LRU") == "cache");
  CHECK(first("кэширование") == "cache");
  CHECK(first("Очереди задач") == "job_queue");
  CHECK(first("ограничить частоту запросов") == "rate_limiter");
  CHECK(first("отмена и повтор действий") == "undo");
  CHECK(first("sign in with a password") == "login");
  CHECK(first("набор для игры") == "game");
  // A word nearly every node has says little, and what hangs on it alone is left out.
  auto all = [](const shop::Catalogue& in, std::string_view words) {
    std::string out;
    for (const auto* n : shop::find_words(in, words)) out += n->id + " ";
    return out;
  };
  CHECK(all(c, "sign in").starts_with("login sessions "));
  CHECK(shop::find_words(c, "sign in").size() < 6);
  shop::Catalogue one;
  one.nodes.push_back(*c.find("cache"));
  CHECK(all(one, "a cache") == "cache ");
  CHECK(first("a queue in the memory") == "job_queue");
  // Small words alone name nothing, beside others they change nothing.
  CHECK(all(c, "nothing like this at all, something for them").empty());
  CHECK(all(c, "мне нужно что-нибудь для этого").empty());
  CHECK(all(c, "I want to have a cache for this") == all(c, "cache"));
  CHECK(shop::find_words(c, "quantum entanglement").empty());
  CHECK(shop::find_words(c, "").empty());
}

TEST_CASE("shop: how much words say of a node, beside the others they found") {
  const auto c = shop::open_shop({}, {});
  const auto found = shop::score_words(c, "a queue of jobs that wait");
  REQUIRE(found.size() > 1);
  CHECK(found.front().node->id == "job_queue");
  CHECK(std::ranges::is_sorted(found, std::ranges::greater{}, &shop::Found::score));
  CHECK(found.back().score > 0);
  std::vector<const shop::Node*> nodes;
  for (const auto& f : found) nodes.push_back(f.node);
  CHECK(nodes == shop::find_words(c, "a queue of jobs that wait"));
  CHECK(shop::score_words(c, "quantum entanglement").empty());
  // Three blocks have this word among their synonyms, one of them is there for it.
  const auto same = shop::score_words(c, "вход");
  REQUIRE(same.size() > 2);
  CHECK(same[0].node->id == "login");
  CHECK(same[0].score > same[1].score);
}

TEST_CASE("shop: a text is cut into its words, its gist is what not every sentence says") {
  CHECK(shop::speech("  Put(key, value): \"Ёлка\" — 2 раза!") == shop::Speech{U"put", U"key", U"value", U"елка", U"2", U"раза"});
  CHECK(shop::speech(" -> ").empty());
  CHECK(shop::gist("a job is not lost") == shop::Speech{U"job", U"lost"});
  CHECK(shop::gist("не то и не это").empty());
}

TEST_CASE("shop: a word in another form is that word") {
  const auto same = [](const std::string& x, const std::string& y) {
    const auto a = shop::speech(x), b = shop::speech(y);
    return a.size() == 1 && b.size() == 1 && shop::same_word(a.front(), b.front());
  };
  using Pairs = std::vector<std::pair<std::string, std::string>>;
  for (const auto& [a, b] : Pairs{{"entry", "entries"}, {"Expired", "expires"}, {"срок", "срока"}, {"ЗАДАНИЕ", "задания"}, {"ёлка", "елка"}}) {
    CAPTURE(a);
    CHECK(same(a, b));
  }
  for (const auto& [a, b] : Pairs{{"put", "pull"}, {"job", "log"}, {"session", "set"}}) {
    CAPTURE(a);
    CHECK_FALSE(same(a, b));
  }
  CHECK_FALSE(shop::same_word(U"", U""));
}

TEST_CASE("shop: how much of a sentence another one says") {
  const auto in = [](const std::string& asked, const std::string& text) { return shop::said_in(shop::gist(asked), shop::speech(text)); };
  auto said = in("an entry is gone when its time is over", "The entries go when their time is over.");
  CHECK(said.words == 4);  // entry gone time over: the others are in every sentence
  CHECK(said.found == 3);
  CHECK(said.share > 0.7);
  CHECK(said.share < 0.75);  // another form of a word is a little less than the word
  CHECK(in("time over", "over time").share == 1);
  CHECK(in("срок записи вышел", "запись исчезает, когда вышел её срок").share > 0.9);
  said = in("that of the", "that of the");
  CHECK(said.words == 0);
  CHECK(said.share == 0);
  CHECK(in("zebra", "").share == 0);
}

TEST_CASE("types: what one block gives goes to another one as it is, or by blocks that turn it (ADR 0114)") {
  const auto c = shop::open_shop({}, {});
  const auto steps = [&](const std::string& from, const std::string& to, const std::string& language = "") {
    const auto w = shop::way(c, from, to, language);
    REQUIRE_MESSAGE(w, (w ? "" : w.error().message));
    std::vector<std::string> out;
    for (const auto& s : w->steps) out.push_back(s.node->id + "." + s.turn->function);
    return list(out);
  };
  CHECK(steps("camera_2d.update", "camera_2d.update.player").empty());
  CHECK(steps("point_up", "camera_2d.update.player") == "coordinates.flip_y");
  CHECK(steps("point_up", "point_share", "cpp") == "coordinates.flip_y\ncoordinates.to_share");
  CHECK(steps("color_text", "color") == "colors.from_text\ncolors.from_bytes");
  const auto to_text = shop::way(c, "color", "color_text");
  REQUIRE(to_text);
  REQUIRE(to_text->steps.size() == 2);
  CHECK_FALSE(to_text->steps[0].turn->loses.empty());

  const auto refusal = [&](const std::string& from, const std::string& to, const std::string& language = "") {
    const auto w = shop::way(c, from, to, language);
    REQUIRE_FALSE(w);
    return w.error().message;
  };
  CHECK(base::contains(refusal("point_up", "seconds"), "nobody turns point_up into seconds"));
  CHECK(base::contains(refusal("point_up", "point_down", "rust"), "in rust"));
  CHECK(base::contains(refusal("metres", "point_up"), "metres is no common type; there are point_down"));
  CHECK(base::contains(refusal("camera_2d.update.place", "point_up"), "camera_2d names no common type for update.place, but for update.player"));
}

TEST_CASE("types: a way that loses nothing goes before a shorter one that does (ADR 0114)") {
  Folder f;
  f.counter();
  f.file("types.ksl", "@type a\nmeans one\n\n@type b\nmeans two\n\n@type c\nmeans three\nru три\nform python a number\n");
  f.file("counter/node.ksl", base::replace_all(kCounter, "version 3\n", "version 3\nturn a c next loses the half\nturn a b next\nturn b c next\nin next.x a\nout next d\n"));
  shop::Catalogue c;
  shop::add_folder(c, f.dir.path());
  REQUIRE_MESSAGE(c.problems.empty(), list(c.problems));
  REQUIRE(c.type("c") != nullptr);
  CHECK(c.type("c")->ru == "три");
  CHECK(c.type("c")->forms.at("python") == "a number");
  const auto w = shop::way(c, "a", "c");
  REQUIRE(w);
  CHECK(w->steps.size() == 2);
  const auto wrong = shop::check_node(c, *c.find("counter"));
  CHECK(has(wrong, "next takes no x"));
  CHECK(has(wrong, "d is no common type"));

  // A type means one thing for ever.
  Folder other;
  other.file("types.ksl", "@type a\nmeans something else\n\n@type e\nru без смысла\n");
  shop::add_folder(c, other.dir.path());
  CHECK(has(c.problems, "a is known as \"one\""));
  CHECK(has(c.problems, "what e means is not said"));
  CHECK(c.type("a")->means == "one");
  CHECK(c.type("e") == nullptr);
}

TEST_CASE("types: a line that is no type of a function says what is expected") {
  for (const auto& [line, says] : std::vector<std::pair<std::string, std::string>>{{"in next a", "expected: in <function>.<parameter> <type>"},
                                                                                  {"out next.x a", "expected: out <function> <type>"},
                                                                                  {"turn a b", "expected: turn <type> <type> <function> [loses <what>]"},
                                                                                  {"turn a b next half", "expected: turn"}}) {
    const auto n = shop::read_node("counter", {{"node.ksl", base::replace_all(kCounter, "version 3\n", "version 3\n" + line + "\n")}}, "ours/counter");
    REQUIRE_FALSE(n);
    CHECK_MESSAGE(base::contains(n.error().message, says), n.error().message);
  }
}
