#include <doctest/doctest.h>

#include <cmath>
#include <initializer_list>
#include <stdexcept>

#include "colors.hpp"

using colors::Bytes, colors::Color, colors::from_bytes, colors::from_text, colors::to_bytes, colors::to_text;

namespace {

struct Wide {  // of another library
  double r, g, b, a;
};
struct Whole {
  int r, g, b, a;
  bool operator==(const Whole&) const = default;
};

}  // namespace

TEST_CASE("colors.G1 a part becomes the nearest step") {
  CHECK(to_bytes(Color{0, 0.5f, 1, 1}) == Bytes{0, 128, 255, 255});
  CHECK(to_bytes<Whole>(Wide{0.4 / 255, 0.6 / 255, 200.4 / 255, 0.25}) == Whole{0, 1, 200, 64});
  CHECK(to_bytes(Color{.r = 0.2f, .g = 0.4f, .b = 0.6f}) == Bytes{51, 102, 153, 255});  // no opacity: full
}

TEST_CASE("colors.G1 what is outside becomes the nearest end") {
  CHECK(to_bytes(Color{-0.5f, 1.5f, 300, -1}) == Bytes{0, 255, 255, 0});
  CHECK(to_bytes(Wide{std::nan(""), 0, 0, 1}) == Bytes{0, 0, 0, 255});
}

TEST_CASE("colors.G2 every byte comes back") {
  for (int n = 0; n < 256; ++n) {
    CHECK(to_bytes<Whole>(from_bytes(Whole{n, 255 - n, n, n})) == Whole{n, 255 - n, n, n});
    CHECK(to_bytes<Whole>(from_bytes<Wide>(Whole{n, 255 - n, n, n})) == Whole{n, 255 - n, n, n});
  }
  CHECK(from_bytes(Bytes{255, 0, 51}) == Color{1, 0, 0.2f, 1});
}

TEST_CASE("colors.G3 a colour is written as the web does") {
  CHECK(to_text(Bytes{255, 136, 0, 255}) == "#ff8800");
  CHECK(to_text(Bytes{1, 2, 3}) == "#010203");
  CHECK(to_text(Bytes{255, 136, 0, 254}) == "#ff8800fe");
  CHECK(to_text(Whole{0, 0, 0, 0}) == "#00000000");
}

TEST_CASE("colors.G3 a text is read in its long and its short form") {
  CHECK(from_text("#ff8800") == Bytes{255, 136, 0, 255});
  CHECK(from_text("#FF880080") == Bytes{255, 136, 0, 128});
  CHECK(from_text("#f80") == Bytes{255, 136, 0, 255});
  CHECK(from_text<Whole>("#f807") == Whole{255, 136, 0, 119});
}

TEST_CASE("colors.G4 a text that is no colour is an error") {
  for (const char* text : {"", "#", "ff8800", "#ff", "#ff880", "#ff88001", "#ff8800001", "#gg8800", "#+18800", "#ff 800", "orange"}) {
    CHECK_THROWS_AS(from_text(text), std::invalid_argument);
  }
}

TEST_CASE("colors.G4 a part that is no byte is an error") {
  for (const Whole color : {Whole{256, 0, 0, 0}, Whole{0, -1, 0, 0}, Whole{0, 0, 0, 256}}) CHECK_THROWS_AS(to_text(color), std::invalid_argument);
}
