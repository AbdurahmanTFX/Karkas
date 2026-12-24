#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/agents/trial_freeze.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::agents;
using base::contains;

namespace {

std::string error_of(const VoidResult& r) { return r ? std::string() : r.error().message; }

struct Trial {
  Trial() {
    test::write(d / "trial.json", "abc");
    test::write(d / "PREREG.md", std::string(56, 'a'));
    test::write(d / "prompts/marker.txt", std::string(1000, 'a'));
  }
  test::TempDir d{"trialfreeze"};
};

}  // namespace

TEST_CASE("trial: a stage is closed by sums that sha256sum reads") {
  Trial t;
  CHECK_FALSE(is_frozen(t.d.path(), "prereg"));
  REQUIRE_MESSAGE(freeze(t.d.path(), "prereg"), "closes");
  CHECK(is_frozen(t.d.path(), "prereg"));
  CHECK(test::read(t.d / "prereg.sha256") ==
        "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a  PREREG.md\n"
        "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3  prompts/marker.txt\n"
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  trial.json\n");
  CHECK(changed_since(t.d.path()).empty());
  CHECK(expect_frozen(t.d.path(), "prereg"));
  CHECK(contains(error_of(freeze(t.d.path(), "prereg")), "closed already"));
}

TEST_CASE("trial: the stages are closed in their order, an empty one is not") {
  Trial t;
  test::write(t.d / "cards/lib/block.ksl", "@block lib\n");
  CHECK(contains(error_of(freeze(t.d.path(), "cards")), "prereg is not closed yet"));
  REQUIRE(freeze(t.d.path(), "prereg"));
  REQUIRE(freeze(t.d.path(), "cards"));
  CHECK(contains(error_of(freeze(t.d.path(), "selection")), "tasks.json is missing"));
  CHECK(contains(error_of(expect_frozen(t.d.path(), "formulas")), "selection is not closed yet"));
  CHECK(contains(error_of(freeze(t.d.path(), "all")), "no stage of a trial"));
}

TEST_CASE("trial: what changed after it was announced stops everything until the reason is written down") {
  Trial t;
  REQUIRE(freeze(t.d.path(), "prereg"));
  test::write(t.d / "cards/lib/block.ksl", "@block lib\n");
  test::write(t.d / "cards/x/block.ksl", "@block x\n");
  REQUIRE(freeze(t.d.path(), "cards"));
  test::write(t.d / "cards/lib/block.ksl", "@block lib2\n");
  std::filesystem::remove(t.d / "cards/x/block.ksl");
  test::write(t.d / "cards/new.ksl", "@block y\n");
  CHECK(changed_since(t.d.path()) == std::vector<std::string>{"cards/lib/block.ksl: changed", "cards/x/block.ksl: gone", "cards/new.ksl: new"});
  CHECK(contains(error_of(expect_frozen(t.d.path(), "cards")), "changed after it was announced: cards/lib/block.ksl"));
  CHECK(expect_frozen(t.d.path(), "prereg"));  // the stages before it stand
  CHECK(contains(error_of(deviate(t.d.path(), "cards", " \n ")), "needs its reason"));
  CHECK(contains(error_of(deviate(t.d.path(), "prereg", "no")), "nothing of prereg changed"));
  REQUIRE(deviate(t.d.path(), "cards", "the block was\ncalled lib2 already"));
  CHECK(expect_frozen(t.d.path(), "cards"));
  test::write(t.d / "PREREG.md", "other");
  REQUIRE(deviate(t.d.path(), "prereg", "a typo"));
  const auto all = deviations(t.d.path());
  REQUIRE(all.size() == 2);
  CHECK(contains(all[0], "cards: cards/lib/block.ksl: changed, cards/x/block.ksl: gone, cards/new.ksl: new. the block was called lib2 already"));
  CHECK(contains(all[1], "prereg: PREREG.md: changed. a typo"));
}
