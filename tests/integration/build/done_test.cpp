// karkas done on a real project of files (docs/adr/0123): the snapshot is the "before", the project's own command runs the tests.
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using List = std::vector<std::string>;

#ifndef _WIN32
namespace {

struct Shop {
  TempDir t{"gate"};
  Env data{"XDG_DATA_HOME", (t.path() / "data").string()};
  fs::path root = t / "shop";
  project::Config cfg;
  Shop() {
    write(root / "project.ksl", "@project shop\nlang    python\n");
    card("cart", "kind leaf\nthread any\nfn total(items) -> int\ninv the sum of all prices\n");
    card("app", "kind entry\nthread main\ncall cart:total\n");
    write(root / "blocks/cart/cart.py", "def total(items):\n    return sum(items)\n");
    write(root / "blocks/cart/tests/contract/test_cart.py", "from cart import total\ndef test_total():\n    assert total([1, 2]) == 3\n");
    write(root / "blocks/app/app.py", "from cart import total\nprint(total([1, 2]))\n");
    cfg.test_command = "true";
    cfg.run_command = "echo 3";
    cfg.done_wait_s = 1;
  }
  void card(const std::string& id, const std::string& lines) { write(root / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines); }
  build::Done done(const std::string& since = "") {
    auto d = build::check_done(root, cfg, since);
    REQUIRE_MESSAGE(d, d.error().message);
    return *d;
  }
};

List kinds(const build::Done& d) {
  List out;
  for (const auto& m : d.missing) out.push_back(m.block.empty() ? m.kind : m.kind + " " + m.block);
  std::ranges::sort(out);
  return out;
}

}  // namespace

TEST_CASE("done: a call replaced by a constant is found, and it was not there before") {
  Shop s;
  const auto from = edit::take_snapshot(s.root, "the shop in two colours");
  REQUIRE(from);
  auto d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK(d.since == from->id);
  CHECK(d.fingerprint == *edit::fingerprint(s.root));
  write(s.root / "blocks/app/app.py", "print(3)  # total() comes later\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"stub app"}), build::to_text(d));
  // The next task finds it there already.
  REQUIRE(edit::take_snapshot(s.root, "another colour"));
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "1 D10"), build::to_text(d));
}

TEST_CASE("done: without a snapshot everything counts, failing tests and a new block without code too") {
  Shop s;
  s.cfg.test_command = "echo '1 failed'; exit 1";
  write(s.root / "blocks/cart/tests/contract/test_cart.py", "from cart import total\ndef test_total():\n    total([1, 2])\n");
  s.card("mail", "kind leaf\nthread any\nfn send(text) -> bool\ninv it comes once\n");
  const auto d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"tests", "untested cart", "unwritten mail"}), build::to_text(d));
  CHECK(d.since.empty());
}

TEST_CASE("done: a file that changes while it is looked at spoils the answer, one a test writes does not") {
  Shop s;
  REQUIRE(edit::take_snapshot(s.root, ""));
  s.cfg.test_command = "echo x > result.txt";
  auto d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  s.cfg.test_command = "echo '# more' >> blocks/cart/cart.py";
  d = s.done();
  CHECK_FALSE(d.ok());
  CHECK_MESSAGE(base::contains(build::to_text(d), "files changed during the check, run it again"), build::to_text(d));
}

TEST_CASE("done: a bug somebody wrote down before excuses its test, one written down during the work only where the work was not") {
  Shop s;
  s.card("bank", "kind leaf\nthread any\nfn pay(sum) -> bool\ninv it pays once\n");
  write(s.root / "blocks/bank/bank.py", "def pay(sum):\n    return True\n");
  write(s.root / "blocks/bank/tests/contract/test_bank.py", "from bank import pay\ndef test_pay():\n    assert pay(1)\n");
  s.cfg.test_command = "echo 'FAILED blocks/cart/tests/contract/test_cart.py::test_total - assert 4 == 3'; exit 1";
  const auto bug = [&](const std::string& block) {
    REQUIRE(project::TicketStore(s.root).create(project::TicketKind::Bug, "human", "the sum of " + block + " is wrong", {}, block));
  };
  REQUIRE(edit::take_snapshot(s.root, "the bank in two colours"));
  write(s.root / "blocks/bank/bank.py", "def pay(sum):\n    return sum > 0\n");
  auto d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"tests cart"}), build::to_text(d));
  bug("cart");  // seen on the way
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  write(s.root / "blocks/cart/cart.py", "def total(items):\n    return 4\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"tests cart"}), build::to_text(d));  // its own fault, whatever it wrote down
  REQUIRE(edit::take_snapshot(s.root, "the cart in two colours"));
  write(s.root / "blocks/cart/cart.py", "def total(items):\n    return 2 + 2\n");
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
}

TEST_CASE("done: a test in a language whose tests Karkas does not read is not called idle") {
  Shop s;
  write(s.root / "blocks/cart/tests/contract/test_cart.py", "from cart import total\ndef test_total():\n    total([1, 2])\n");
  write(s.root / "blocks/app/tests/contract/test_app.sh", "python3 ../app.py | cmp - expected.txt\n");
  const auto d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"untested cart"}), build::to_text(d));
}

TEST_CASE("done: a project whose cards cannot be read is not done") {
  Shop s;
  write(s.root / "project.ksl", "@project\n@@\n");
  const auto d = s.done();
  CHECK(kinds(d) == List{"errors"});
}
#endif
