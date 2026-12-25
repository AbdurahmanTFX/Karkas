#include <doctest/doctest.h>

#include <vector>

#include "login.hpp"

namespace {

struct Bench {
  double wait = 0;
  std::vector<std::string> checked, opened;
  login::Login door{{
      [](const std::string& name) { return name == "ann" ? std::optional(login::Account{"user 1", "stored:pw"}) : std::nullopt; },
      [this](const std::string& password, const std::string& stored) {
        checked.push_back(stored);
        return stored == "stored:" + password;
      },
      [this](const std::string& user) {
        opened.push_back(user);
        return "token of " + user;
      },
      [this](const std::string& name) { return name == "ann" ? wait : 0; },
      "stored:nobody",
  }};
};
using List = std::vector<std::string>;

}  // namespace

TEST_CASE("login.G1 the right name and password open a session") {
  Bench b;
  const auto a = b.door.sign_in("ann", "pw");
  CHECK(a.token == "token of user 1");
  CHECK(a.wait == 0);
  CHECK(b.opened == List{"user 1"});
}

TEST_CASE("login.G1 a wrong password opens none") {
  Bench b;
  CHECK_FALSE(b.door.sign_in("ann", "wrong").token);
  CHECK(b.door.sign_in("ann", "wrong").wait == 0);
  CHECK_FALSE(b.door.sign_in("ann", "").token);
  CHECK(b.opened.empty());
}

TEST_CASE("login.G1 a name is taken without regard to case and spaces around it") {
  Bench b;
  CHECK(b.door.sign_in(" Ann\n", "pw").token);
  CHECK(b.door.sign_in("ANN", "pw").token);
  CHECK_FALSE(b.door.sign_in("an n", "pw").token);
  CHECK_FALSE(b.door.sign_in("  ", "pw").token);
}

TEST_CASE("login.G2 an unknown name looks like a wrong password") {
  Bench b;
  const auto wrong = b.door.sign_in("ann", "x");
  const auto unknown = b.door.sign_in("zoe", "x");
  CHECK(wrong.token == unknown.token);
  CHECK(wrong.wait == unknown.wait);
  CHECK(b.checked == List{"stored:pw", "stored:nobody"});  // the same work
  CHECK_FALSE(b.door.sign_in("zoe", "nobody").token);      // not even with the password of nobody
  CHECK(b.opened.empty());
}

TEST_CASE("login.G3 too many attempts have to wait, the right password too") {
  Bench b;
  b.wait = 7.5;
  const auto a = b.door.sign_in("Ann", "pw");
  CHECK_FALSE(a.token);
  CHECK(a.wait == 7.5);
  b.wait = 0;
  CHECK(b.door.sign_in("ann", "pw").token);
}

TEST_CASE("login.G3 an attempt that has to wait does no work") {
  Bench b;
  b.wait = 0.5;
  b.door.sign_in("ann", "pw");
  CHECK(b.checked.empty());
  CHECK(b.opened.empty());
}
