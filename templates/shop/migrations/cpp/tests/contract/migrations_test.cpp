#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <vector>

#include "migrations.hpp"

namespace {

using List = std::vector<std::string>;
struct Bench {
  List saved;
  bool broken = false;
  migrations::Migrations<std::string> all{{
      [](const std::string& data) { return std::optional(data + "a"); },
      [this](const std::string& data) { return broken ? std::nullopt : std::optional(data + "b"); },
      [](const std::string& data) { return std::optional(data + "c"); },
  }};

  migrations::Result<std::string> run(int version, const std::string& data) {
    return all.run(version, data, [this](int v, const std::string& d) {
      saved.push_back(std::to_string(v) + d);
      return true;
    });
  }
};

}  // namespace

TEST_CASE("migrations.G1 every step from the version of the data on runs once") {
  Bench b;
  CHECK(b.run(0, "").data == "abc");
  const auto r = b.run(1, "x");
  CHECK(r.done);
  CHECK(r.version == 3);
  CHECK(r.data == "xbc");
  using Numbers = std::vector<int>;  // any type
  const migrations::Migrations<Numbers> grow({[](const Numbers& all) { return std::optional(Numbers(all.size() + 1, 4)); }});
  CHECK(grow.run(0, {1, 2}, [](int, const Numbers&) { return true; }).data == Numbers{4, 4, 4});
}

TEST_CASE("migrations.G1 data of today is left alone") {
  Bench b;
  const auto r = b.run(3, "x");
  CHECK(r.done);
  CHECK(r.data == "x");
  CHECK(b.saved.empty());
  CHECK(b.all.today() == 3);
}

TEST_CASE("migrations.G1 every version on the way is saved") {
  Bench b;
  b.run(0, "");
  CHECK(b.saved == List{"1a", "2ab", "3abc"});
}

TEST_CASE("migrations.G2 a step that fails leaves the last good version") {
  Bench b;
  b.broken = true;
  const auto r = b.run(0, "");
  CHECK_FALSE(r.done);
  CHECK(r.version == 1);
  CHECK(r.data == "a");
  CHECK(b.saved == List{"1a"});
  b.broken = false;
  CHECK(b.run(r.version, r.data).data == "abc");
  const auto full = b.all.run(0, "", [](int, const std::string&) { return false; });  // it could not be saved
  CHECK_FALSE(full.done);
  CHECK(full.version == 0);
  CHECK(full.data == "");
}

TEST_CASE("migrations.G3 data of a newer program is refused") {
  Bench b;
  for (const int version : {4, -1}) {
    const auto r = b.run(version, "x");
    CHECK_FALSE(r.done);
    CHECK(r.version == version);
    CHECK(r.data == "x");
  }
  CHECK(b.saved.empty());
}
