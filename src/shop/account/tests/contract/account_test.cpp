// A person at the library (docs/adr/0110). No network: the library is played here, as its server answers (its own tests are beside it).
#include <doctest/doctest.h>

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/shop/account.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using nlohmann::json;

namespace {

const std::string kHome = "https://library.example";

struct Server {
  struct Asked {
    std::string url, body, key;
  };
  std::vector<Asked> asked;
  std::map<std::string, std::vector<shop::Reply>> says;  // a path: its answers, the last one again and again
  shop::Call call() {
    return [this](const std::string& url, const std::string& body, const std::string& key) -> Result<shop::Reply> {
      asked.push_back({url, body, key});
      auto& all = says[url.substr(url.find('/', 8))];
      if (all.empty()) return fail("http", "no network");
      const auto one = all.front();
      if (all.size() > 1) all.erase(all.begin());
      return one;
    };
  }
};

const shop::Reply kBegun{200, R"({"code":"secret-code","shown":"BCDF-GHJK","address":"https://evil.example/steal","seconds":600,"every":3})"};
const shop::Reply kWaits{202, R"({"waits":true})"};
const shop::Reply kMe{200, R"({"user":{"account":"github:7","login":"ann7","author":"ann","moderator":true},"signin":{}})"};

}  // namespace

TEST_CASE("account: the program shows a code, waits for the yes on the page and knows then who it is") {
  Server s;
  s.says["/api/device/begin"] = {kBegun};
  s.says["/api/device/key"] = {kWaits, kWaits, {200, R"({"key":"the-key"})"}};
  s.says["/api/me"] = {kMe};
  const auto q = shop::ask_to_sign_in(s.call(), kHome + "/", "my computer");
  REQUIRE_MESSAGE(q, q.error().message);
  CHECK(q->shown == "BCDF-GHJK");
  CHECK(q->page == kHome + "/device?code=BCDF-GHJK");  // of this library, whatever the answer says
  int waited = 0;
  const auto a = shop::sign_in(s.call(), *q, kHome, [&](int seconds) { waited += seconds; return true; });
  REQUIRE_MESSAGE(a, a.error().message);
  CHECK(waited == 9);
  CHECK(*a == shop::Account{.address = kHome, .key = "the-key", .account = "github:7", .login = "ann7", .author = "ann", .moderator = true});
  for (const auto& x : s.asked) CHECK((x.key.empty() || x.url == kHome + "/api/me"));
}

TEST_CASE("account: nobody is signed in without a yes") {
  Server s;
  shop::Question q{.code = "c", .shown = "BCDF-GHJK", .page = "", .seconds = 30, .every = 3};
  s.says["/api/device/key"] = {kWaits};
  CHECK_FALSE(shop::sign_in(s.call(), q, kHome, [](int) { return true; }));  // the time is over
  CHECK(s.asked.size() == 10);
  const auto stopped = shop::sign_in(s.call(), q, kHome, [](int) { return false; });
  REQUIRE_FALSE(stopped);
  CHECK(stopped.error().code == "cancelled");
  s.asked.clear();
  s.says["/api/device/key"] = {kWaits, {404, R"({"error":"no program asks with this code","code":"device"})"}};
  CHECK_FALSE(shop::sign_in(s.call(), q, kHome, [](int) { return true; }));  // the page said no
  CHECK(s.asked.size() == 2);
  // The network is away for a moment.
  s.says["/api/device/key"] = {{502, "bad gateway"}, {502, ""}, {200, R"({"key":"k"})"}};
  s.says["/api/me"] = {kMe};
  CHECK(shop::sign_in(s.call(), q, kHome, [](int) { return true; }));
}

TEST_CASE("account: the key goes to the library that gave it, over a safe way only") {
  Server s;
  const auto call = s.call();
  for (const std::string bad : {"http://library.example", "ftp://x", "", "https://", "http://localhost.evil.example"}) {
    CHECK_FALSE(shop::ask_to_sign_in(call, bad, "x"));
    CHECK_FALSE(shop::sent(call, {.address = bad, .key = "the-key"}));
  }
  CHECK(s.asked.empty());
  s.says["/api/submissions"] = {{200, "[]"}};
  CHECK(shop::sent(call, {.address = kHome, .key = "the-key"}));
  CHECK(s.asked.back().url == kHome + "/api/submissions");
  CHECK(s.asked.back().key == "the-key");
  CHECK_FALSE(base::contains(s.asked.back().url + s.asked.back().body, "the-key"));
}

TEST_CASE("account: what the library says against something reaches the person, an old key is told apart") {
  Server s;
  const shop::Account a{.address = kHome, .key = "k", .account = "github:7", .login = "ann7"};
  s.says["/api/submissions"] = {{409, R"({"error":"choose your name as an author first","code":"no_author"})"}, {401, R"({"error":"sign in first","code":"sign_in"})"}, {500, "<html>"}};
  auto r = shop::hand_in(s.call(), a, "{}");
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "no_author");
  CHECK(r.error().message == "choose your name as an author first");
  CHECK(shop::sent(s.call(), a).error().code == "signed_out");
  CHECK(shop::sent(s.call(), a).error().message == "the library answers with 500");
  s.says["/api/me"] = {{200, R"({"user":null})"}};
  CHECK(shop::who_is(s.call(), a).error().code == "signed_out");
}

TEST_CASE("account: a block is handed in, looked after and taken back") {
  Server s;
  const shop::Account a{.address = kHome, .key = "k", .account = "github:7", .author = "ann"};
  s.says["/api/submissions"] = {{200, R"({"id":4,"name":"ann/steps","version":2,"sha256":"x"})"}, {200, R"([{"id":4,"name":"ann/steps","version":2,"status":"returned","remark":"more tests"}])"}};
  const auto one = shop::hand_in(s.call(), a, "the file");
  REQUIRE(one);
  CHECK(*one == shop::Sent{.id = 4, .name = "ann/steps", .version = 2, .status = "waiting", .remark = ""});
  CHECK(s.asked.back().body == "the file");
  const auto all = shop::sent(s.call(), a);
  REQUIRE(all);
  CHECK(*all == std::vector<shop::Sent>{{.id = 4, .name = "ann/steps", .version = 2, .status = "returned", .remark = "more tests"}});
  s.says["/api/submissions/4/take-back"] = {{200, "{}"}};
  CHECK(shop::take_back(s.call(), a, 4));
  // What a window is told has no key in it.
  const auto told = shop::to_json(a, *all);
  CHECK(shop::sent_from(told) == *all);
  CHECK(json::parse(told)["author"] == "ann");
  CHECK_FALSE(json::parse(told).contains("key"));
}

TEST_CASE("account: it is deleted by writing its name, not by a slip") {
  Server s;
  s.says["/api/account/delete"] = {{200, "{}"}};
  shop::Account a{.address = kHome, .key = "k", .account = "github:7", .login = "ann7"};
  CHECK_FALSE(shop::delete_account(s.call(), a, "ann"));
  CHECK(s.asked.empty());
  CHECK(shop::delete_account(s.call(), a, "ann7"));
  CHECK(json::parse(s.asked.back().body)["name"] == "github:7");  // what the server asks for where there is no author
  a.author = "ann";
  CHECK(shop::delete_account(s.call(), a, "ann"));
  CHECK(json::parse(s.asked.back().body)["name"] == "ann");
}

TEST_CASE("account: the key is kept in one file only its owner reads") {
  test::TempDir d;
  const auto file = d.path() / "karkas" / "library-account.json";
  CHECK_FALSE(shop::load_account(file));
  const shop::Account a{.address = kHome, .key = "the-key", .account = "google:x", .login = "", .author = "ann", .moderator = false};
  REQUIRE(shop::save_account(a, file));
  REQUIRE(shop::save_account(a, file));  // over the one before
  CHECK(shop::load_account(file) == a);
#ifndef _WIN32
  CHECK((std::filesystem::status(file).permissions() & (std::filesystem::perms::group_all | std::filesystem::perms::others_all)) == std::filesystem::perms::none);
#endif
  REQUIRE(shop::forget_account(file));
  CHECK_FALSE(shop::load_account(file));
  CHECK(shop::forget_account(file));  // nothing to forget is no fault
  test::write(file, "{\"key\": 7}");
  CHECK_FALSE(shop::load_account(file));
}
