// A new version beside the blocks that work with it (docs/adr/0125).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/proving.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using kk::test::write;


namespace {

// `below` gives a number, `above` adds to it: it is handed the object of the other one.
struct Two {
  test::TempDir dir{"takers"};
  void below(const std::string& code) const {
    write(dir / "below/node.ksl", "@node below\ngroup   ours\nversion 3\n\n@block below\npurpose gives a number\nkind    leaf\nthread  any\nfn      value() -> int\ninv     it is one\n"
                                  "give    below.G1 computes(next_number) ev=value\nproof   below.G1 \"it is one\"\n");
    write(dir / "below/python/below.py", code);
    write(dir / "below/python/tests/unit/test_below.py", base::replace_all(kHead, "MODULE", "below") + "    def test_below_G1_it_is_one(self):\n        self.assertEqual(below.value(), 1)\n");
  }
  Two() {
    write(dir / "words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
    below("def value():\n    return 1\n");
    write(dir / "above/node.ksl", "@node above\ngroup   ours\ntake    below\n\n@block above\npurpose adds one to it\nkind    leaf\nthread  any\nfn      more() -> int\ninv     it is two\n"
                                  "give    above.G1 computes(next_number) ev=more\nproof   above.G1 \"it is two\"\n");
    write(dir / "above/python/above.py", "def more(below):\n    return below.value() + 1\n");
    write(dir / "above/python/tests/unit/test_above.py", base::replace_all(kHead, "MODULE", "above") + "    def test_above_G1_it_is_two(self):\n        import below\n        self.assertEqual(above.more(below), 2)\n");
    write(dir / "alone/node.ksl", "@node alone\ngroup   ours\n\n@block alone\npurpose stands alone\nkind    leaf\nthread  any\nfn      nothing() -> int\n");
    write(dir / "alone/python/alone.py", "def nothing():\n    return 0\n");
    write(dir / "both/node.ksl", "@node both\nru      оба\ngroup   kit\ntake    above alone\n");
  }
  [[nodiscard]] shop::Catalogue open() const {
    shop::Catalogue c;
    shop::add_folder(c, dir.path());
    REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
    return c;
  }
  static constexpr const char* kHead = "import sys\nimport unittest\nfrom pathlib import Path\n\nsys.path.insert(0, str(Path(__file__).resolve().parents[2]))\nsys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'below'))\n"
                                       "import MODULE\n\n\nclass T(unittest.TestCase):\n";
};

}  // namespace

TEST_CASE("takers: a new version that breaks a block that works with it is told, with the tests that fail (ADR 0125)") {
  const Two t;
  const auto run = [&](const char* id) {
    const auto c = t.open();
    const test::TempDir at("takers_run");
    const auto r = shop::verify_takers(c, *c.find(id), at.path());
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return base::join(*r, "\n");
  };
  CHECK(run("below").empty());
  CHECK(run("alone").empty());  // nobody takes it
  t.below("def value():\n    return '1'\n");
  const auto said = run("below");
  CHECK_MESSAGE(said.starts_with("above python: 1 test fails with below 3"), said);
  CHECK_MESSAGE(base::contains(said, "TypeError"), said);
}

TEST_CASE("takers: tests with stand-ins say nothing of a new version, the example with the real block does (ADR 0125)") {
  const Two t;
  write(t.dir / "above/python/tests/unit/test_above.py", base::replace_all(Two::kHead, "MODULE", "above") +
                                                             "    def test_above_G1_it_is_two(self):\n        class One:\n            value = staticmethod(lambda: 1)\n        self.assertEqual(above.more(One), 2)\n");
  write(t.dir / "above/python/example/main.py", "import sys\nfrom pathlib import Path\n\nfor name in ('above', 'below'):\n    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / name))\n"
                                                "import above\nimport below\n\nif above.more(below) != 2:\n    sys.exit('they do not fit together')\n");
  const auto run = [&] {
    const auto c = t.open();
    const test::TempDir at("takers_run");
    const auto r = shop::verify_takers(c, *c.find("below"), at.path());
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return base::join(*r, "\n");
  };
  CHECK(run().empty());
  t.below("def value():\n    return 2\n");
  const auto said = run();
  CHECK_MESSAGE(said.starts_with("above python: the example fails with below 3"), said);
  CHECK_MESSAGE(base::contains(said, "they do not fit together"), said);
}

TEST_CASE("takers: a new version is tried with each code of it, also with the one on a base (ADR 0125)") {
  const Two t;
  const auto store = [&](const std::string& code) {
    write(t.dir / "below/node.ksl", base::replace_all(test::read(t.dir / "below/node.ksl"), "version 3\n\n", "version 3\nbase    store Store: it is kept\n\n"));
    write(t.dir / "below/python.store/below.py", code);
  };
  const auto run = [&] {
    const auto c = t.open();
    const test::TempDir at("takers_run");
    const auto r = shop::verify_takers(c, *c.find("below"), at.path());
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return base::join(*r, "\n");
  };
  store("def value():\n    return 1\n");
  CHECK(run().empty());
  store("def value():\n    return '1'\n");
  const auto said = run();
  CHECK_MESSAGE(said.starts_with("above python: 1 test fails with below 3 on store"), said);
}

TEST_CASE("takers: a block whose library is not here was not tried, and this is said without a trace (ADR 0125)") {
  const Two t;
  write(t.dir / "above/node.ksl", base::replace_all(test::read(t.dir / "above/node.ksl"), "take    below\n", "take    below\ninstall python nowhere-lib 1.0 MIT import=nowhere_lib\n"));
  write(t.dir / "above/python/above.py", "import nowhere_lib\n\n\ndef more(below):\n    return nowhere_lib.add(below.value())\n");
  const auto c = t.open();
  const test::TempDir at("takers_run");
  const auto r = shop::verify_takers(c, *c.find("below"), at.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::join(*r, "\n") == "above python: not tried with below 3, nowhere-lib 1.0 is not installed here", base::join(*r, "\n"));
}

TEST_CASE("takers: the example of a kit runs with the real blocks, and a new version is tried by it (ADR 0127)") {
  const Two t;
  const std::string head = "import sys\nfrom pathlib import Path\n\nfor name in ('above', 'below', 'alone'):\n    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / name))\n"
                           "import above\nimport alone\nimport below\n\n";
  write(t.dir / "both/python/example/main.py", head + "if above.more(below) + alone.nothing() != 2:\n    sys.exit('they do not fit together')\n");
  const auto problems = [&] {
    const auto c = t.open();
    const test::TempDir at("kit_run");
    const auto v = shop::verify(c, *c.find("both"), "python", at.path());
    REQUIRE_MESSAGE(v, (v ? "" : v.error().str()));
    CHECK(v->gives.empty());  // it has no code to change
    return base::join(v->problems, "\n");
  };
  CHECK(problems() == "");
  {
    const auto c = t.open();
    const test::TempDir at("kit_text");
    const auto v = shop::verify(c, *c.find("both"), "python", at.path());
    REQUIRE(v);
    CHECK(shop::to_text(*v) == "both (python): its example runs with the real blocks\n");
    const auto none = shop::verify(c, *c.find("both"), "javascript", at.path() / "more");
    REQUIRE_FALSE(none);
    CHECK(none.error().message == "both is a kit without an example in javascript: verify its nodes");
  }
  // A new version that its own tests and those of `above` do not notice.
  t.below("def value():\n    return 1.5\n");
  const auto c = t.open();
  const test::TempDir at("takers_run");
  const auto r = shop::verify_takers(c, *c.find("below"), at.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto said = base::join(*r, "\n");
  CHECK_MESSAGE(base::contains(said, "both python: the example fails with below 3"), said);
  CHECK_MESSAGE(base::contains(problems(), "they do not fit together"), problems());
}
