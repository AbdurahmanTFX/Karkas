#include <doctest/doctest.h>

#include "settings.hpp"

namespace {

using List = std::vector<std::string>;

settings::Settings editor() {
  const auto number = [](const std::string& v) { return !v.empty() && v.find_first_not_of("0123456789") == std::string::npos; };
  return settings::Settings({{"font", {"Mono", {}}}, {"size", {"12", number}}, {"theme", {"dark", {}}}});
}

}  // namespace

TEST_CASE("settings.G1 a setting has the value that was set last") {
  auto s = editor();
  CHECK(s.set("size", "14"));
  CHECK(s.set("size", "16"));
  CHECK(s.get("size") == "16");
  CHECK(s.get("font") == "Mono");
}

TEST_CASE("settings.G2 a value that does not fit is refused") {
  auto s = editor();
  s.set("size", "14");
  CHECK_FALSE(s.set("size", "big"));
  CHECK_FALSE(s.set("size", ""));
  CHECK(s.get("size") == "14");
}

TEST_CASE("settings.G3 a name nobody defined is refused") {
  auto s = editor();
  CHECK_FALSE(s.set("colour", "red"));
  CHECK(s.get("colour") == "");
  CHECK(s.save() == "");
}

TEST_CASE("settings.G4 a setting that was reset has its default") {
  auto s = editor();
  s.set("size", "14");
  s.set("theme", "light");
  s.reset("size");
  s.reset("colour");
  CHECK(s.get("size") == "12");
  CHECK(s.get("theme") == "light");
}

TEST_CASE("settings.G5 what was saved is loaded") {
  auto s = editor();
  s.set("font", "Sans = \\n Serif\nBold");
  s.set("size", "9");
  auto t = editor();
  t.set("theme", "light");  // a file that does not name it brings the default back
  CHECK(t.load(s.save()).empty());
  CHECK(t.get("font") == "Sans = \\n Serif\nBold");
  CHECK(t.get("size") == "9");
  CHECK(t.get("theme") == "dark");
}

TEST_CASE("settings.G5 only what differs from the defaults is saved") {
  auto s = editor();
  s.set("size", "14");
  s.set("theme", "light");
  s.set("theme", "dark");
  CHECK(s.save() == "size = 14\n");
}

TEST_CASE("settings.G6 a file with a wrong entry brings the others and says so") {
  auto s = editor();
  CHECK(s.load("# mine\n\n  theme = light  \r\nsize = big\ncolour = red\n font=Sans\n") ==
        List{"line 4: size has a value that does not fit", "line 5: colour is no setting"});
  CHECK(s.get("theme") == "light");
  CHECK(s.get("font") == "Sans");
  CHECK(s.get("size") == "12");
}

TEST_CASE("settings.G6 a damaged file leaves the defaults and is told") {
  auto s = editor();
  CHECK(s.load("size\n{{{") == List{"line 1: size has a value that does not fit", "line 2: {{{ is no setting"});
  CHECK(s.get("size") == "12");
  CHECK(s.load("").empty());
}
