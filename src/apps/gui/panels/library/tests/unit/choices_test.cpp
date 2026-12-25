#include "choices.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace kk;
using namespace kk::gui;
using Ids = std::vector<std::string>;

namespace {

ShopInfo project_of(Ids languages) {
  ShopInfo p;
  p.open = languages.empty();
  p.languages = std::move(languages);
  return p;
}

project::Change change_of(const std::string& status, const std::string& line, char op = '+') {
  project::Change c;
  c.id = "C-0007";
  c.status.value = status;
  c.diff.push_back({op, line, {}});
  return c;
}

}  // namespace

TEST_CASE("choices: a block is shown in the language somebody chose, else in one of the project") {
  const Languages all = {.own = {"cpp", "javascript", "python"}, .whole = {"cpp", "javascript", "python"}};
  const auto web = project_of({"javascript", "python"});
  CHECK(language_to_show(web, all, {}) == "javascript");
  CHECK(language_to_show(web, all, {"python"}) == "python");
  CHECK(language_to_show(web, all, {"cpp"}) == "cpp");  // to look at, though the project has none
  CHECK(language_to_show(web, all, {"rust", "", "python"}) == "python");
  CHECK(language_to_show(web, {.own = {"cpp", "python"}, .whole = {"cpp", "python"}}, {}) == "python");
  CHECK(language_to_show(project_of({"rust"}), all, {}) == "python");
  CHECK(language_to_show(project_of({}), {.own = {"cpp"}, .whole = {"cpp"}}, {}) == "cpp");
  CHECK(language_to_show(web, {}, {"python"}).empty());

  // What comes along has no code in C++: another language of the project is better, C++ is better than none of the project's.
  const Languages login = {.own = {"cpp", "javascript", "python"}, .whole = {"javascript", "python"}};
  CHECK(language_to_show(project_of({"cpp", "python"}), login, {}) == "python");
  CHECK(language_to_show(project_of({"cpp"}), login, {}) == "cpp");
  CHECK(language_to_show(project_of({"cpp", "python"}), login, {"cpp"}) == "cpp");
  CHECK(language_to_show(project_of({}), {.own = {"cpp"}, .whole = {}}, {}) == "cpp");
}

TEST_CASE("choices: only the languages the project can take are offered, all of a block where it can take none") {
  const Ids all = {"cpp", "javascript", "python"};
  CHECK(languages_to_offer(project_of({"cpp"}), all, "") == Ids{"cpp"});
  CHECK(languages_to_offer(project_of({"python", "javascript", "rust"}), all, "python") == Ids{"javascript", "python"});
  CHECK(languages_to_offer(project_of({}), all, "cpp") == all);
  CHECK(languages_to_offer(project_of({"rust"}), all, "python") == all);  // to look at: the page says that the project has none
  CHECK(languages_to_offer(project_of({"cpp"}), {}, "").empty());
  // Somebody looks at it in another one, by the filter of the list: that one stands there too, or the row would hide what is shown.
  CHECK(languages_to_offer(project_of({"cpp"}), all, "python") == Ids{"cpp", "python"});
  CHECK(languages_to_offer(project_of({"cpp"}), {"cpp"}, "python") == Ids{"cpp"});
}

TEST_CASE("choices: it is taken in the language that is shown, where the project has it") {
  const auto web = project_of({"javascript", "python"});
  CHECK(takes_language(web, "python"));
  CHECK_FALSE(takes_language(web, "cpp"));
  CHECK(language_to_take(web, "python") == "python");
  CHECK(language_to_take(web, "cpp").empty());
  CHECK(language_to_take(web, "").empty());
  // A project that has not chosen yet is told one.
  const auto open = project_of({});
  CHECK(takes_language(open, "cpp"));
  CHECK(language_to_take(open, "cpp") == "cpp");
  CHECK(language_to_take(open, "") == "python");
}

TEST_CASE("choices: of the bases somebody chose the block stands on the one it has code for") {
  const auto shop = shop::open_shop({}, {});
  const auto &passwords = *shop.find("passwords"), &login = *shop.find("login");
  CHECK(variant_to_show(passwords, "python", {"sqlite", "argon2"}) == "python.argon2");  // sqlite is for what comes along
  CHECK(variant_to_show(passwords, "python", {"sqlite"}) == "python");
  CHECK(variant_to_show(passwords, "python", {}) == "python");
  CHECK(variant_to_show(passwords, "cpp", {"argon2"}) == "cpp");
  CHECK(variant_to_show(login, "python", {"sqlite", "argon2"}) == "python");
  CHECK(variant_to_show(login, "", {"sqlite"}).empty());
}

TEST_CASE("choices: one block stands on one base, what comes along with it may stand on others") {
  const auto shop = shop::open_shop({}, {});
  const auto &cache = *shop.find("cache"), &login = *shop.find("login"), &service = *shop.find("web_service");
  CHECK(with_base(cache, {}, "sqlite") == Ids{"sqlite"});
  CHECK(with_base(cache, {"argon2"}, "sqlite") == Ids{"sqlite"});
  CHECK(with_base(login, {"argon2"}, "sqlite") == Ids{"argon2", "sqlite"});
  CHECK(with_base(login, {"argon2", "sqlite"}, "sqlite") == Ids{"argon2", "sqlite"});
  CHECK(with_base(service, {"argon2"}, "sqlite") == Ids{"argon2", "sqlite"});
}

TEST_CASE("choices: a page begins with what the project has") {
  const auto shop = shop::open_shop({}, {});
  const auto &cache = *shop.find("cache"), &login = *shop.find("login");
  auto web = project_of({"javascript", "python"});
  CHECK_FALSE(as_taken(web, cache, {&cache}));
  web.taken["cache"] = {.block = "data.cache", .language = "python", .base = "sqlite"};
  const auto there = as_taken(web, cache, {&cache});
  REQUIRE(there);
  CHECK(there->block == "data.cache");
  CHECK(there->language == "python");
  CHECK(there->bases == Ids{"sqlite"});
  CHECK(there->whole);

  // What comes along counts: the login has no code on SQLite, its sessions have.
  const auto all = shop::with_taken(shop, login);
  for (const auto* n : all) web.taken[n->id] = {.block = n->id, .language = "python", .base = n->id == "sessions" ? "sqlite" : n->id == "passwords" ? "argon2" : ""};
  const auto way_in = as_taken(web, login, all);
  REQUIRE(way_in);
  CHECK(way_in->block == "login");
  CHECK(way_in->bases == Ids{"argon2", "sqlite"});
  web.taken.erase("passwords");
  CHECK_FALSE(as_taken(web, login, all)->whole);

  // A kit is no block: it is there when all it brings is, its language is the one they have in common.
  const auto& service = *shop.find("web_service");
  const auto inside = shop::with_taken(shop, service);
  CHECK_FALSE(as_taken(web, service, inside));
  for (const auto* n : inside) web.taken[n->id] = {.block = n->id, .language = "javascript", .base = ""};
  REQUIRE(as_taken(web, service, inside));
  CHECK(as_taken(web, service, inside)->block.empty());
  CHECK(as_taken(web, service, inside)->language == "javascript");
  web.taken[inside.back()->id].language = "python";
  CHECK(as_taken(web, service, inside)->language.empty());
}

TEST_CASE("choices: a block is on its way when a change that waits brings it") {
  const std::vector<project::Change> pending = {change_of("pending", "origin  shop:cache@1 lang=python base=sqlite")};
  const auto waits = waiting_for(pending, "cache");
  REQUIRE(waits);
  CHECK(waits->change->id == "C-0007");
  CHECK(waits->from.lang == "python");  // and this variant of it
  CHECK(waits->from.base == "sqlite");
  CHECK_FALSE(waiting_for(pending, "cach"));
  const std::vector<project::Change> plain = {change_of("pending", "origin shop:cache")};
  REQUIRE(waiting_for(plain, "cache"));
  CHECK(waiting_for(plain, "cache")->from.base.empty());
  CHECK_FALSE(waiting_for({change_of("approved", "origin shop:cache@1")}, "cache"));
  CHECK_FALSE(waiting_for({change_of("pending", "origin shop:cache@1", '-')}, "cache"));
  CHECK_FALSE(waiting_for({change_of("pending", "purpose shop:cache@1")}, "cache"));
}
