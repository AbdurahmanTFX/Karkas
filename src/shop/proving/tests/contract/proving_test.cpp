// A node measured by its own tests (docs/adr/0096).
#include "kk/shop/proving.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using kk::test::read;
using kk::test::write;

namespace {

constexpr const char* kNode = R"(@node counter
ru      считает до предела
group   ours
G1      число растёт на один
G2      дальше предела не считает

@block counter
purpose counts up to a limit
kind    leaf
fn      add() -> bool
fn      value() -> int
inv     every add makes the number one larger
inv     the number never passes the limit
give    counter.G1 computes(next_number) ev=add,value
give    counter.G2 limits(next_number) ev=add
proof   counter.G1 "the number grows by one"
proof   counter.G2 "it stops at the limit"
)";
constexpr const char* kCode = R"(class Counter:
    def __init__(self, limit):
        self.limit = limit
        self.count = 0

    def add(self):
        if self.count >= self.limit:
            return False
        self.count += 1
        return True

    def value(self):
        return self.count
)";
constexpr const char* kTests = R"(import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from counter import Counter


class CounterTest(unittest.TestCase):
    def test_counter_G1_the_number_grows_by_one(self):
        c = Counter(3)
        self.assertEqual(c.value(), 0)
        self.assertIs(c.add(), True)
        self.assertEqual(c.value(), 1)
        self.assertIs(c.add(), True)
        self.assertEqual(c.value(), 2)

    def test_counter_G2_it_stops_at_the_limit(self):
        c = Counter(2)
        self.assertIs(c.add(), True)
        self.assertIs(c.add(), True)
        self.assertIs(c.add(), False)
        self.assertEqual(c.value(), 2)
)";

struct Shop {
  Shop() {
    write(dir / "words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
    write(dir / "counter/node.ksl", kNode);
    write(dir / "counter/python/counter.py", kCode);
    write(dir / "counter/python/tests/unit/test_counter.py", kTests);
  }
  // The nodes as they lie there now.
  [[nodiscard]] shop::Catalogue open() const {
    shop::Catalogue c;
    shop::add_folder(c, dir.path());
    REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
    return c;
  }
  shop::Verified verify(int most = 20) const {
    const auto c = open();
    test::TempDir project("proving");
    auto v = shop::verify(c, *c.find("counter"), "python", project / "p", {.most = most, .example_time = std::chrono::seconds(2), .on_step = {}});
    REQUIRE_MESSAGE(v, (v ? "" : v.error().str()));
    return std::move(*v);
  }
  test::TempDir dir{"shop"};
};

bool without_python() { return base::find_installed("python3").empty(); }
bool has(const std::vector<std::string>& lines, std::string_view part) { return base::contains(base::join(lines, "\n"), part); }

}  // namespace

TEST_CASE("verify: tests that notice every small wrong change make a node one to believe") {
  if (without_python()) return;
  const Shop shop;
  const auto v = shop.verify();
  CHECK_MESSAGE(v.problems.empty(), base::join(v.problems, "\n"));
  CHECK(v.node == "counter");
  CHECK(v.variant == "python");
  CHECK(v.tests == 2);
  REQUIRE(v.gives.size() == 2);
  CHECK(v.gives[0].ref == "counter:counter.G1");
  CHECK(v.gives[0].killed > 5);
  CHECK(v.gives[0].elsewhere.size() == 1);  // that it stops at the limit is the promise of G2
  CHECK(v.gives[1].kill_rate() == doctest::Approx(1));
  CHECK(v.noticed() == doctest::Approx(1));

  // It is written beside the node, and holds for these files only.
  const auto before = shop.open();
  CHECK(before.find("counter")->kill("python", 1) == -1);
  REQUIRE(shop::keep(*before.find("counter"), v));
  CHECK(shop.open().find("counter")->noticed("python") == doctest::Approx(1));
  CHECK(shop.open().find("counter")->kill("python", 1) == doctest::Approx(v.gives[0].kill_rate()).epsilon(0.01));
  CHECK(shop.open().find("counter")->kill("python", 2) == doctest::Approx(1));
}

TEST_CASE("verify: a guarantee whose tests miss too much is named with what they miss") {
  if (without_python()) return;
  const Shop shop;
  const auto file = shop.dir / "counter/python/tests/unit/test_counter.py";
  // No test comes to the limit.
  write(file, base::replace_all(kTests, "        self.assertIs(c.add(), False)\n        self.assertEqual(c.value(), 2)\n", ""));
  auto v = shop.verify();
  REQUIRE(v.gives.size() == 2);
  CHECK(v.noticed() < 1);
  CHECK(base::contains(shop::to_text(v), "noticed by none: blocks/counter/counter.py:7"));
  // The other test notices what breaks: the node is well tested, this guarantee is not.
  write(file, base::replace_all(kTests, "        self.assertIs(c.add(), True)\n        self.assertIs(c.add(), True)\n        self.assertIs(c.add(), False)\n        self.assertEqual(c.value(), 2)\n", "        c.add()\n"));
  v = shop.verify();
  REQUIRE(v.gives.size() == 2);
  CHECK(v.gives[1].kill_rate() < 0.1);
  CHECK(has(v.problems, "G2: its tests notice 0 of"));
  CHECK(base::contains(shop::to_text(v), "noticed only by others: blocks/counter/counter.py:7"));
}

TEST_CASE("verify: a test that fails, a test that is not there, a file no guarantee speaks of") {
  if (without_python()) return;
  const Shop shop;
  write(shop.dir / "counter/python/counter.py", base::replace_all(kCode, "self.count += 1", "self.count += 2"));
  auto v = shop.verify();
  CHECK(v.tests == 0);
  CHECK(v.gives.empty());
  CHECK(has(v.problems, "test_counter_G1_the_number_grows_by_one fails"));
  CHECK(has(v.problems, "test_counter.py"));  // where

  write(shop.dir / "counter/python/counter.py", kCode);
  write(shop.dir / "counter/python/tests/unit/test_counter.py", base::replace_all(kTests, "test_counter_G2_it_stops", "test_it_stops"));
  v = shop.verify(1);
  CHECK(v.gives.size() == 1);
  CHECK(has(v.problems, "python: no test \"test_counter_G2_it_stops_at_the_limit\""));
}

TEST_CASE("verify: the example of a node is run (ADR 0104)") {
  if (without_python()) return;
  const Shop shop;
  const std::string example = "import sys\nfrom pathlib import Path\nsys.path.insert(0, str(Path(__file__).resolve().parents[1]))\nfrom counter import Counter\nc = Counter(2)\nc.add()\n";
  write(shop.dir / "counter/python/example/main.py", example + "print(c.value())\n");
  CHECK_MESSAGE(shop.verify(1).problems.empty(), base::join(shop.verify(1).problems, "\n"));

  write(shop.dir / "counter/python/example/main.py", example + "print(c.values())\n");
  auto v = shop.verify(1);
  CHECK_MESSAGE(has(v.problems, "the example fails"), base::join(v.problems, "\n"));
  CHECK(has(v.problems, "no attribute 'values'"));
  CHECK(v.gives.empty());  // first it has to work

  write(shop.dir / "counter/python/example/main.py", "import time\ntime.sleep(60)\n");
  v = shop.verify(1);
  CHECK_MESSAGE(has(v.problems, "the example does not end"), base::join(v.problems, "\n"));

  std::filesystem::remove(shop.dir / "counter/python/example/main.py");
  write(shop.dir / "counter/python/example/start.py", "print(1)\n");
  CHECK(has(shop.verify(1).problems, "the example has no main.py"));
}

TEST_CASE("verify: what the check of a project says of the node is a problem of the node") {
  if (without_python()) return;
  const Shop shop;
  write(shop.dir / "counter/node.ksl", base::replace_all(kNode, "fn      value() -> int\n", "fn      value() -> int\nfn      reset() -> void\n"));
  const auto v = shop.verify(1);
  CHECK(has(v.problems, "reset"));
}

TEST_CASE("verify: only a node with code in the language is measured") {
  const auto c = shop::open_shop({}, {});
  test::TempDir dir("proving");
  auto refusal = [&](const char* node, const char* language) {
    const auto v = shop::verify(c, *c.find(node), language, dir / "p");
    REQUIRE_FALSE(v);
    return v.error().message;
  };
  CHECK(base::contains(refusal("web_service", "cpp"), "kit"));
  CHECK(base::contains(refusal("passwords", "cpp"), "no code in cpp"));
  CHECK_FALSE(std::filesystem::exists(dir / "p"));
}

TEST_CASE("verify: the text of what was found") {
  shop::Verified v{"counter", "python", "0123456789abcdef", 2, {}, {}};
  build::GuaranteeCheck g;
  g.ref = "counter:counter.G1";
  g.killed = 9;
  g.alive = 1;
  g.survivors.push_back({"blocks/counter/counter.py", {"bound", 7, 0, 0, "", "a >= b -> a > b"}});
  v.gives.push_back(g);
  CHECK(v.noticed() == doctest::Approx(0.9));
  CHECK(shop::to_text(v) ==
        "counter (python): 2 tests pass, they notice 90% of the small wrong changes in its code\n"
        "  G1  9 of 10 by its own tests (90%)\n"
        "      noticed by none: blocks/counter/counter.py:7  a >= b -> a > b\n");
  v.gives[0].killed = 5;
  v.gives[0].alive = 5;
  v.gives[0].elsewhere.assign(4, {"blocks/counter/counter.py", {"constant", 5, 0, 0, "", "0 -> 1"}});
  CHECK(v.noticed() == doctest::Approx(0.9));
  CHECK(base::contains(shop::to_text(v), "  G1  5 of 10 by its own tests (50%), 4 more by others\n      noticed by none:"));
  // Too few: what its own tests have to notice too.
  v.gives[0].killed = 4;
  v.gives[0].alive = 6;
  CHECK(base::contains(shop::to_text(v), "      noticed by none: blocks/counter/counter.py:7  a >= b -> a > b\n      noticed only by others: blocks/counter/counter.py:5  0 -> 1\n"));
  v.problems.push_back("no");
  CHECK(base::contains(shop::to_text(v), "  not to be believed yet: no\n"));
}

TEST_CASE("verify: the line of a measure takes the place of the older one") {
  const Shop shop;
  shop::Verified v{"counter", "python", "0123456789abcdef", 2, {}, {}};
  build::GuaranteeCheck g;
  g.ref = "counter:counter.G2";
  g.killed = 18;
  g.alive = 2;
  g.elsewhere.resize(1);
  v.gives.push_back(g);
  const auto file = shop.dir / "counter/node.ksl";
  REQUIRE(shop::keep(*shop.open().find("counter"), v));
  const std::string line = "checked python code=0123456789abcdef all=0.95 G2=0.90\n";
  CHECK(read(file) == base::replace_all(kNode, "предела не считает\n", "предела не считает\n" + line));
  v.variant = "javascript";
  REQUIRE(shop::keep(*shop.open().find("counter"), v));
  v.variant = "python";
  v.gives[0].alive = 0;
  v.gives[0].elsewhere.clear();
  REQUIRE(shop::keep(*shop.open().find("counter"), v));
  CHECK(read(file) == base::replace_all(kNode, "предела не считает\n", "предела не считает\nchecked python code=0123456789abcdef all=1.00 G2=1.00\nchecked javascript code=0123456789abcdef all=0.95 G2=0.90\n"));
  // A node that came with the program has no file to write to.
  const auto c = shop::open_shop({}, {});
  CHECK_FALSE(shop::keep(*c.find("cache"), v));
}

TEST_CASE("verify: a node from the internet stays as it came") {
  const Shop shop;
  const auto card = read(shop.dir / "counter/node.ksl");
  test::TempDir store("library");
  test::write(store.path() / "blocks/counter/node.ksl", card);
  shop::Catalogue c;
  shop::add_library(c, store.path());
  REQUIRE(c.find("counter") != nullptr);
  const auto kept = shop::keep(*c.find("counter"), {"counter", "python", "0123456789abcdef", 2, {}, {}});
  REQUIRE_FALSE(kept);
  CHECK(base::contains(kept.error().message, "came from the library in the internet"));
  CHECK(read(store.path() / "blocks/counter/node.ksl") == card);
}

TEST_CASE("apart: a program sees no network, no folder of the person and writes only where it works (ADR 0113)") {
  test::TempDir work("work"), home("home");
  write(home / "secret.txt", "a key");
  write(work / "try.py", R"(import os, socket, sys
def fails(does):
    try:
        does()
    except OSError:
        return True
    return False
home = sys.argv[1]
print("network", fails(lambda: socket.create_connection(("1.1.1.1", 53), 2)))
print("read", fails(lambda: open(home + "/secret.txt")))
print("write", fails(lambda: open(home + "/new.txt", "w")))
print("system", fails(lambda: open("/usr/new.txt", "w")))
print("env", "KK_SECRET" in os.environ)
open("out.txt", "w").write("done")
)");
  const test::Env secret("KK_SECRET", "a key");
  const auto python = base::find_installed("python3");
  const auto argv = shop::apart({python, "try.py", home.path().string()}, work.path(), {});
  if (python.empty() || !argv) return;  // no bubblewrap here: nothing is run then
  const auto r = base::run({.argv = *argv, .cwd = work.path(), .timeout = std::chrono::seconds(30), .clean_env = false});
  REQUIRE(r);
  if (base::contains(r->output, "bwrap:")) return;  // the system forbids it to make a room of its own
  CHECK(r->output == "network True\nread True\nwrite True\nsystem True\nenv False\n");
  CHECK(read(work / "out.txt") == "done");
  CHECK_FALSE(std::filesystem::exists(home / "new.txt"));
}
