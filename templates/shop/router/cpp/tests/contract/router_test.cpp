#include <doctest/doctest.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "router.hpp"

namespace {

using Params = std::map<std::string, std::string>;
using List = std::vector<std::string>;

router::Router<std::string> notes() {
  router::Router<std::string> r;
  r.add("GET", "/notes/{id}", "read");
  r.add("GET", "/notes/new", "form");
  r.add("GET", "/notes", "list");
  r.add("POST", "/notes", "create");
  r.add("GET", "/{user}/notes/{id}", "theirs");
  return r;
}

}  // namespace

TEST_CASE("router.G1 a path finds its route") {
  const auto r = notes();
  CHECK(r.find("GET", "/notes").route == "list");
  CHECK(r.find("POST", "/notes").route == "create");
  CHECK(r.find("GET", "/notes/7").route == "read");
  CHECK(r.find("GET", "/notes/7").params == Params{{"id", "7"}});
  CHECK(r.find("GET", "/ann/notes/7").params == Params{{"user", "ann"}, {"id", "7"}});
  router::Router<std::function<int(int)>> calls;  // any type, a function too
  calls.add("GET", "/one", [](int n) { return n + 1; });
  calls.add("GET", "/ten", [](int n) { return n + 10; });
  CHECK((*calls.find("GET", "/ten").route)(5) == 15);
}

TEST_CASE("router.G1 a fixed part goes before a parameter") {
  auto r = notes();
  CHECK(r.find("GET", "/notes/new").route == "form");
  CHECK(r.find("GET", "/notes/new").params.empty());
  r.add("GET", "/a/{x}/{y}", "early");
  r.add("GET", "/{x}/b/c", "late");
  r.add("GET", "/a/{x}/c", "best");
  CHECK(r.find("GET", "/a/b/c").route == "best");
  CHECK(r.find("GET", "/a/b/d").route == "early");
}

TEST_CASE("router.G1 a path nobody added finds nothing") {
  const auto r = notes();
  for (const char* path : {"/", "", "/note", "/notes/7/8/9", "/notes/", "notes", "/Notes", "/notes/{id}/"}) {
    CHECK_FALSE(r.find("GET", path).route);
    CHECK(r.find("GET", path).allowed.empty());
  }
}

TEST_CASE("router.G2 parameters come decoded") {
  const auto r = notes();
  CHECK(r.find("GET", "/notes/a%20b").params == Params{{"id", "a b"}});
  CHECK(r.find("GET", "/notes/%D0%AF%d0%b9").params == Params{{"id", "Яй"}});
  CHECK(r.find("GET", "/n%6Ftes/new").route == "form");
}

TEST_CASE("router.G2 an encoded slash stays inside its part") {
  CHECK(notes().find("GET", "/notes/a%2Fb").params == Params{{"id", "a/b"}});
}

TEST_CASE("router.G2 a broken encoding stays as it is") {
  const auto r = notes();
  for (const char* text : {"100%", "%z1", "%1z", "a%2"}) CHECK(r.find("GET", std::string("/notes/") + text).params == Params{{"id", text}});
}

TEST_CASE("router.G3 a path with other methods says which ones") {
  auto r = notes();
  const auto found = r.find("DELETE", "/notes");
  CHECK_FALSE(found.route);
  CHECK(found.allowed == List{"GET", "POST"});
  r.add("DELETE", "/notes/new", "drop");
  CHECK(r.find("PUT", "/notes/new").allowed == List{"GET", "DELETE"});
}
