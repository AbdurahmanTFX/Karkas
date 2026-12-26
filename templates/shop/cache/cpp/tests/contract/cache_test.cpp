#include <doctest/doctest.h>

#include <memory>
#include <string>

#include "cache.hpp"

using Cache = cache::Cache<std::string, std::string>;

TEST_CASE("cache.G1 a value that was put comes back") {
  Cache c(2);
  c.put("a", "1");
  CHECK(c.get("a") == "1");
  CHECK_FALSE(c.get("b"));
  cache::Cache<int, std::shared_ptr<const std::string>> pictures(2);  // any types: here a number and something large that is shared
  const auto picture = std::make_shared<const std::string>("pixels");
  pictures.put(7, picture);
  CHECK(pictures.get(7).value() == picture);
}

TEST_CASE("cache.G1 a second put replaces the first") {
  Cache c(2);
  c.put("b", "3");
  c.put("a", "1");
  c.put("a", "2");
  CHECK(c.get("a") == "2");
  CHECK(c.size() == 2);
  CHECK(c.get("b") == "3");  // nobody had to go for it
}

TEST_CASE("cache.G1 what was removed is gone") {
  Cache c(2);
  c.put("a", "1");
  CHECK(c.remove("a"));
  CHECK_FALSE(c.remove("a"));
  CHECK_FALSE(c.get("a"));
}

TEST_CASE("cache.G2 the entry nobody asked for the longest goes") {
  Cache c(2);
  c.put("a", "1");
  c.put("b", "2");
  CHECK(c.get("a"));
  c.put("c", "3");
  CHECK_FALSE(c.get("b"));
  CHECK(c.get("a") == "1");
  CHECK(c.get("c") == "3");
}

TEST_CASE("cache.G2 one whose time is over goes before one that lives") {
  double now = 0;
  Cache c(2, 10, [&] { return now; });
  c.put("old", "1");
  now = 5;
  c.put("young", "2");
  CHECK(c.get("old"));  // used last, but over sooner
  now = 11;
  c.put("new", "3");
  CHECK(c.get("young") == "2");
  CHECK(c.get("new") == "3");
}

TEST_CASE("cache.G3 it is gone when its time is over") {
  double now = 100;
  Cache c(2, 10, [&] { return now; });
  c.put("a", "1");
  now = 109.9;
  CHECK(c.get("a") == "1");
  now = 110;
  CHECK_FALSE(c.get("a"));
  CHECK_FALSE(c.remove("a"));  // it takes no room either
}

TEST_CASE("cache.G3 a put begins the time anew") {
  double now = 0;
  Cache c(2, 10, [&] { return now; });
  c.put("a", "1");
  now = 6;
  c.put("a", "2");
  now = 12;
  CHECK(c.get("a") == "2");
}

TEST_CASE("cache.G3 without a time it stays") {
  double now = 0;
  Cache c(2, 0, [&] { return now; });
  c.put("a", "1");
  now = 1e9;
  CHECK(c.get("a") == "1");
  const double before = cache::steady_seconds();
  CHECK(cache::steady_seconds() >= before);
}

TEST_CASE("cache.G4 never more than the limit") {
  double now = 0;
  Cache c(3, 10, [&] { return now; });
  for (int i = 0; i < 10; ++i) {
    c.put(std::to_string(i), "x");
    CHECK(c.size() == (i < 3 ? static_cast<std::size_t>(i) + 1 : 3));
  }
  now = 10;
  CHECK(c.size() == 0);  // those that are over do not count
  Cache one(1);
  one.put("a", "1");
  one.put("b", "2");
  CHECK_FALSE(one.get("a"));
  CHECK(one.get("b") == "2");
}

TEST_CASE("cache.G4 a limit of nothing keeps nothing") {
  Cache c(0);
  c.put("a", "1");
  CHECK_FALSE(c.get("a"));
  CHECK(c.size() == 0);
}
