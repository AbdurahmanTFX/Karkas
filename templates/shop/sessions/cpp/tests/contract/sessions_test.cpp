#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "sessions.hpp"

namespace {

struct Bench {
  double now = 0;
  sessions::Sessions<std::string> all{10, 100, [this] { return now; }};
};

}  // namespace

TEST_CASE("sessions.G1 an open session is found by its token") {
  Bench b;
  const auto ann = b.all.open("ann");
  const auto bob = b.all.open("bob");
  CHECK(b.all.find(ann) == "ann");
  CHECK(b.all.find(bob) == "bob");
  CHECK_FALSE(b.all.find("ann"));
  CHECK_FALSE(b.all.find(""));
  sessions::Sessions<int> numbered(10, 100);  // a user of any type
  CHECK(numbered.find(numbered.open(42)) == 42);
}

TEST_CASE("sessions.G1 a session that is used goes on") {
  Bench b;
  const auto token = b.all.open("ann");
  for (b.now = 9; b.now < 50; b.now += 9) CHECK(b.all.find(token) == "ann");
}

TEST_CASE("sessions.G2 a session nobody used ends") {
  Bench b;
  const auto token = b.all.open("ann");
  b.now = 9.9;
  CHECK(b.all.find(token));
  b.now = 19.9;
  CHECK_FALSE(b.all.find(token));
  b.now = 0;
  CHECK_FALSE(b.all.find(token));  // it does not come back
}

TEST_CASE("sessions.G2 a session ends after its longest time though it is used") {
  Bench b;
  const auto token = b.all.open("ann");
  for (b.now = 9; b.now < 100; b.now += 9) CHECK(b.all.find(token));
  b.now = 100;
  CHECK_FALSE(b.all.find(token));
}

TEST_CASE("sessions.G2 sessions that ended do not stay in memory") {
  Bench b;
  for (int i = 0; i < 5; ++i) b.all.open("ann");
  CHECK(b.all.size() == 5);
  b.now = 10;
  b.all.open("bob");
  CHECK(b.all.size() == 1);
  const double before = sessions::steady_seconds();
  CHECK(sessions::steady_seconds() >= before);
}

TEST_CASE("sessions.G3 a token is long and random") {
  Bench b;
  const auto token = b.all.open("ann");
  CHECK(token.size() == 64);  // 32 bytes
  CHECK(token.find_first_not_of("0123456789abcdef") == std::string::npos);
  CHECK(token != b.all.open("ann"));
}

TEST_CASE("sessions.G3 a token that is taken is drawn again") {
  std::vector<std::string> drawn = {"c", "a", "a"};
  sessions::Sessions<std::string> all(10, 100, [] { return 0.0; }, [&] {
    const auto token = drawn.back();
    drawn.pop_back();
    return token;
  });
  CHECK(all.open("ann") == "a");
  CHECK(all.open("bob") == "c");
  CHECK(all.find("a") == "ann");
}

TEST_CASE("sessions.G4 a closed session is gone") {
  Bench b;
  const auto token = b.all.open("ann");
  const auto other = b.all.open("ann");
  CHECK(b.all.close(token));
  CHECK_FALSE(b.all.close(token));
  CHECK_FALSE(b.all.find(token));
  CHECK(b.all.find(other));
}

TEST_CASE("sessions.G4 every session of a user is closed at once") {
  Bench b;
  const auto phone = b.all.open("ann");
  const auto desk = b.all.open("ann");
  const auto bob = b.all.open("bob");
  CHECK(b.all.close_all("ann") == 2);
  CHECK_FALSE(b.all.find(phone));
  CHECK_FALSE(b.all.find(desk));
  CHECK(b.all.find(bob));
}
