#include <doctest/doctest.h>

#include <stdexcept>

#include "logger.hpp"

namespace {

using logger::Level;
using Lines = std::vector<std::string>;

logger::Options options(Level level = Level::Debug, std::size_t keep = 100) {
  logger::Options o;
  o.level = level;
  o.keep = keep;
  o.now = [] { return std::string("12:00"); };
  return o;
}

struct Bench {
  Lines written;
  logger::Logger log{[this](const std::string& line) { written.push_back(line); }, options()};
};

}  // namespace

TEST_CASE("logger.G1 only the chosen level and above are written") {
  Lines written;
  logger::Logger log([&](const std::string& line) { written.push_back(line); }, options(Level::Warn));
  for (const auto level : {Level::Debug, Level::Info, Level::Warn, Level::Error}) log.log(level, "x");
  CHECK(written == Lines{"12:00 warn x", "12:00 error x"});
  CHECK(logger::Options{}.level == Level::Info);
}

TEST_CASE("logger.G2 the last lines of every level are kept") {
  Lines written;
  logger::Logger log([&](const std::string& line) { written.push_back(line); }, options(Level::Error, 2));
  log.log(Level::Info, "a");
  log.log(Level::Debug, "b");
  CHECK(log.last() == Lines{"12:00 info a", "12:00 debug b"});
  log.log(Level::Info, "c");
  CHECK(log.last() == Lines{"12:00 debug b", "12:00 info c"});
  CHECK(written.empty());
}

TEST_CASE("logger.G2 a sink that fails disturbs nobody") {
  logger::Logger log([](const std::string&) { throw std::runtime_error("disk full"); }, options());
  CHECK_NOTHROW(log.log(Level::Error, "a"));
  CHECK(log.last() == Lines{"12:00 error a"});
}

TEST_CASE("logger.G3 the value of a secret field is not written") {
  Bench b;
  b.log.log(Level::Info, "in", {{"user", "ann"}, {"password", "pw"}, {"accessToken", "abc"}, {"API_KEY", "xyz"}});
  CHECK(b.written == Lines{"12:00 info in user=ann password=*** accessToken=*** API_KEY=***"});
  CHECK(b.log.last() == b.written);
}

TEST_CASE("logger.G4 a line has its time, level, message and fields") {
  Bench b;
  b.log.log(Level::Warn, "disk almost full", {{"free", "12"}, {"path", "/a b"}, {"note", ""}, {"said", "\"a=b\""}});
  CHECK(b.written == Lines{"12:00 warn disk almost full free=12 path=\"/a b\" note=\"\" said=\"\\\"a=b\\\"\""});
  const auto now = logger::utc_time();
  REQUIRE(now.size() == 20);
  CHECK(now[10] == 'T');
  CHECK(now.back() == 'Z');
}

TEST_CASE("logger.G4 a message is one line whatever it holds") {
  Bench b;
  b.log.log(Level::Info, "a\n12:00 error forged\r\x1b[31m", {{"x", "b\nc"}});
  REQUIRE(b.written.size() == 1);
  CHECK(b.written[0] == "12:00 info a\\n12:00 error forged  [31m x=b\\nc");
}
