// A variant of a block by somebody else than its author (docs/adr/0135).
#include "kk/shop/variants.hpp"

#include <doctest/doctest.h>

#include <map>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using List = std::vector<std::string>;
using Files = std::map<std::string, std::string>;

namespace {

constexpr const char* kCard = R"(@node counter
by      ann
ru      считает
group   ours
not     it does not draw
version 3
base    sqlite SQLite: in a file
install python.sqlite Python 3.10+
checked python code=0123456789abcdef all=0.95 G1=0.90

@block counter
purpose counts
kind    leaf
fn      next() -> int
inv     every number is one more than the last
give    counter.G1 computes(next_number) ev=next
proof   counter.G1 "numbers grow by one"
)";

Files files() {
  return {{"node.ksl", kCard},
          {"about.md", "# counter\n"},
          {"python/counter.py", "def next(): ...\n"},
          {"python/tests/unit/test_counter.py", "def test_counter_G1_numbers_grow_by_one():\n    pass\n"},
          {"python/example/main.py", "import counter\n"},
          {"python.sqlite/counter.py", "import sqlite3\n"}};
}

shop::Node node(const Files& f) {
  const auto n = shop::read_node("counter", f, "counter");
  REQUIRE_MESSAGE(n, (n ? "" : n.error().str()));
  return *n;
}

// What bob made of it: the version, a folder and its lines.
Files with_redis() {
  auto f = files();
  f["node.ksl"] = base::replace_all(base::replace_all(kCard, "version 3\n", "version 4\n"), "\n\n@block",
                                    "\nbase    redis Redis: on a server\nright   net it asks the server\ninstall python.redis redis 7.0.1 MIT\nvariant python.redis by bob\nchecked python.redis code=1 all=0.90 G1=0.80\n\n@block");
  f["python.redis/counter.py"] = "import redis\n";
  return f;
}

struct Place {
  test::TempDir dir;
  shop::Begun begin(const std::string& variant, const shop::Node& n = node(files()), const std::string& who = "bob") const {
    const auto b = shop::begin_variant(n, variant, who, dir.path());
    REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
    return *b;
  }
  std::string refused(const std::string& variant, const shop::Node& n = node(files()), const std::string& who = "bob") const {
    const auto b = shop::begin_variant(n, variant, who, dir.path());
    return b ? "" : b.error().message;
  }
  shop::Node lies() const {
    shop::Catalogue c;
    shop::add_folder(c, dir.path());
    REQUIRE_MESSAGE(c.nodes.size() == 1, base::join(c.problems, "\n"));
    return c.nodes.front();
  }
};

}  // namespace

TEST_CASE("variant: a new base begins with the code of its language, the rest of the block is as it was") {
  const Place p;
  const auto b = p.begin("python.redis");
  CHECK(b.version == 4);
  CHECK(b.files == List{"python.redis/counter.py"});
  CHECK(test::read(p.dir.path() / "counter/python.redis/counter.py") == "def next(): ...\n");
  const auto n = p.lies();
  CHECK(n.version == 4);
  CHECK(n.author == "ann");
  CHECK(n.writers == std::map<std::string, std::string>{{"python.redis", "bob"}});
  CHECK(n.files_of("python.redis").contains("tests/unit/test_counter.py"));
  const auto a = shop::added(node(files()), n, "bob");
  CHECK(a.variants == List{"python.redis"});
  CHECK_MESSAGE(a.touched.empty(), base::join(a.touched, "\n"));
  // What is left is said: the base is known to nobody yet.
  CHECK(base::contains(base::join(b.write, "\n"), "base redis"));
  CHECK_FALSE(base::contains(base::join(b.write, "\n"), "/tests"));
}

TEST_CASE("variant: another language needs tests and an example of its own") {
  const Place p;
  const auto b = p.begin("javascript");
  CHECK(b.files.empty());
  CHECK(std::filesystem::is_directory(p.dir.path() / "counter/javascript"));
  const auto left = base::join(b.write, "\n");
  CHECK(base::contains(left, "javascript/tests"));
  CHECK(base::contains(left, "javascript/example"));
  CHECK_FALSE(base::contains(left, "base "));
  CHECK(base::contains(base::join(p.begin("javascript.sqlite").write, "\n"), "javascript/tests"));  // neither has the base without its language
}

TEST_CASE("variant: what lies there is never written over") {
  const Place p;
  p.begin("python.redis");
  test::write(p.dir.path() / "counter/python.redis/counter.py", "import redis  # mine\n");
  const auto again = p.begin("python.redis");
  CHECK(again.there);
  CHECK(again.files.empty());
  CHECK(test::read(p.dir.path() / "counter/python.redis/counter.py") == "import redis  # mine\n");
  p.begin("python.files");  // a second one goes beside it
  CHECK(p.lies().writers == std::map<std::string, std::string>{{"python.files", "bob"}, {"python.redis", "bob"}});
  CHECK(test::read(p.dir.path() / "counter/python.redis/counter.py") == "import redis  # mine\n");
  // The library went on meanwhile.
  auto later = files();
  later["node.ksl"] = base::replace_all(kCard, "version 3\n", "version 5\n");
  CHECK(base::contains(p.refused("python.redis", node(later)), "move it away first"));
  // Something else has that name.
  const Place q;
  test::write(q.dir.path() / "counter/notes.txt", "mine\n");
  CHECK(base::contains(q.refused("python.redis"), "move it away first"));
  CHECK(test::read(q.dir.path() / "counter/notes.txt") == "mine\n");
}

TEST_CASE("variant: what is no variant is refused with a reason") {
  const Place p;
  CHECK(base::contains(p.refused("klingon"), "in cpp, python and javascript"));
  CHECK(base::contains(p.refused("rust"), "in cpp, python and javascript"));  // a language Karkas knows, whose tests it cannot run one by one
  for (const char* wrong : {"python.", "python.Redis", "python.a.b", "python.re dis", "python.../x", "", ".redis"}) {
    CAPTURE(wrong);
    CHECK(p.refused(wrong) != "");
  }
  CHECK(base::contains(p.refused("python"), "has python already, written by ann"));
  CHECK(base::contains(p.refused("python.redis", node(with_redis()), "eve"), "written by bob"));
  CHECK(p.refused("python.redis", node(files()), "") != "");
  CHECK(p.refused("python.redis", node(files()), "Bob B") != "");
  CHECK(std::filesystem::is_empty(p.dir.path()));
}

TEST_CASE("variant: its writer repairs it, the author of the block needs no line for an own one") {
  const Place p;
  const auto b = p.begin("python.redis", node(with_redis()));
  CHECK(b.version == 5);
  CHECK(b.write.empty());
  CHECK(p.lies().files.at("python.redis/counter.py") == "import redis\n");
  const Place q;
  q.begin("python.redis", node(files()), "ann");
  CHECK(q.lies().writers.empty());
}

TEST_CASE("added: everything that is more than a variant is named") {
  const auto before = node(files());
  const auto touched = [&](const Files& now, const std::string& who = "bob") { return base::join(shop::added(before, node(now), who).touched, "|"); };
  CHECK(touched(with_redis()) == "");
  for (const char* path : {"about.md", "python/counter.py", "python/tests/unit/test_counter.py", "python/example/main.py", "python.sqlite/counter.py", "about.ru.md", "python/more.py", "cpp/api/counter.hpp"}) {
    CAPTURE(path);
    auto f = with_redis();
    f[path] = "another text\n";
    CHECK(touched(f) == path);
  }
  auto gone = with_redis();
  gone.erase("python.sqlite/counter.py");
  CHECK(touched(gone) == "python.sqlite/counter.py");
  for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{{"group   ours", "group   web"},
                                                                                 {"not     it does not draw\n", ""},
                                                                                 {"all=0.95", "all=1.00"},
                                                                                 {"install python.sqlite Python 3.10+", "install python.sqlite Python 3.14+"},
                                                                                 {"base    sqlite SQLite: in a file", "base    sqlite SQLite: in two files"},
                                                                                 {"fn      next() -> int\n", "fn      next() -> int\nfn      more() -> int\n"},
                                                                                 {"purpose counts", "purpose counts best"},
                                                                                 {"by      ann", "by      bob"},
                                                                                 {"@node counter\n", "@node counter\nfind    best\n"}}) {
    CAPTURE(from);
    auto f = with_redis();
    REQUIRE(base::contains(f["node.ksl"], from));
    f["node.ksl"] = base::replace_all(f["node.ksl"], from, to);
    CHECK(touched(f).starts_with("node.ksl: "));
  }
  // Nobody takes a variant for theirs that somebody else wrote, or adds one in the name of another.
  CHECK(touched(with_redis(), "eve") != "");
  CHECK(shop::added(before, node(with_redis()), "eve").variants.empty());
  auto taken = files();
  taken["node.ksl"] = base::replace_all(kCard, "\n\n@block", "\nvariant python by bob\n\n@block");
  CHECK(touched(taken) == "node.ksl: variant python by bob");
  CHECK(shop::added(before, before, "bob").variants.empty());
}
