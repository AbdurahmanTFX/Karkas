// The ready blocks of the shop in the window (docs/adr/0096): read when their page is open; what is taken there is a change that waits.
#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"
#include "wait_for.hpp"

using namespace kk;
using test::wait_for;

TEST_CASE("window: the shop is read when its page is open, what is taken waits for its approval") {
  const test::TempDir p;
  test::write(p / "project.ksl", "@project post\nlang    python\n");
  test::write(p / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  test::write(p / "blocks/app/main.py", "print('ready')\n");
  gui::Worker w(p.path(), project::Config{}, [] {});
  gui::Request r;
  w.set_request(r);
  auto m = wait_for(w, [](const gui::Model& x) { return x.snap != nullptr; });
  REQUIRE(m);
  CHECK_FALSE(m->shop.nodes);
  r.shop = true;
  w.set_request(r);
  m = wait_for(w, [](const gui::Model& x) { return x.shop.nodes != nullptr; });
  REQUIRE(m);
  CHECK(m->shop.nodes->find("cache") != nullptr);
  CHECK(m->shop.languages == std::vector<std::string>{"python"});
  CHECK_FALSE(m->shop.open);
  CHECK_FALSE(m->shop.imported);
  CHECK(m->shop.taken.empty());

  shop::TakeOptions how;
  how.users = {"app"};
  how.bases = {"sqlite"};
  w.take_nodes({"cache"}, how);
  m = wait_for(w, [](const gui::Model& x) { return x.took.count == 1; });
  REQUIRE(m);
  CHECK(m->took.error == "");
  CHECK(m->took.change == "C-0001");
  REQUIRE(m->changes.size() == 1);
  CHECK(m->changes[0].status.value == "pending");
  CHECK(m->shop.taken.empty());
  CHECK_FALSE(std::filesystem::exists(p / "blocks/cache"));

  w.approve_change("C-0001");
  m = wait_for(w, [](const gui::Model& x) { return x.shop.taken.contains("cache"); });
  REQUIRE(m);
  CHECK(m->shop.taken.at("cache") == gui::TakenNode{.block = "cache", .language = "python", .base = "sqlite"});  // the only language of the project
  CHECK(std::filesystem::exists(p / "blocks/cache/cache.py"));
  // What it is there for already is no change, and the reason is said.
  w.take_nodes({"cache"}, how);
  m = wait_for(w, [](const gui::Model& x) { return x.took.count == 2; });
  REQUIRE(m);
  CHECK(m->took.change == "");
  CHECK(base::contains(m->took.error, "the project has it already: cache"));
  CHECK(m->changes.size() == 1);
}

TEST_CASE("window: the shop beside imported code, and with the language still open") {
  const test::TempDir old;
  test::write(old / "project.ksl", "@project post\nlang    python javascript\n");
  test::write(old / "blocks/old/block.ksl", "@block old\npurpose sorts the letters\nkind    leaf\nthread  main\nfiles   old.py\ninv     nothing is lost\n");
  test::write(old / "old.py", "x = 1\n");
  gui::Request r;
  r.shop = true;
  gui::Worker w(old.path(), project::Config{}, [] {});
  w.set_request(r);
  auto m = wait_for(w, [](const gui::Model& x) { return x.shop.nodes != nullptr; });
  REQUIRE(m);
  CHECK(m->shop.imported);
  CHECK(m->shop.languages == std::vector<std::string>{"python", "javascript"});

  const test::TempDir fresh;
  test::write(fresh / "project.ksl", "@project post\nlang    auto\n");
  gui::Worker other(fresh.path(), project::Config{}, [] {});
  other.set_request(r);
  m = wait_for(other, [](const gui::Model& x) { return x.shop.nodes != nullptr; });
  REQUIRE(m);
  CHECK(m->shop.open);
  CHECK(m->shop.languages.empty());
}
