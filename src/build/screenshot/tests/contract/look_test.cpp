// Does the program start, is its window empty (docs/adr/0123): made pictures, and programs of a line.
#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/build/look.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using build::Seen;

namespace {

constexpr std::uint32_t kWhite = 0xffffff, kDark = 0x221a18;

build::Picture picture(int w, int h, const std::function<std::uint32_t(int, int)>& at) {
  build::Picture p{w, h, {}};
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) p.pixels.push_back(at(x, y));
  }
  return p;
}

bool in_box(int x, int y) { return x >= 2 && x < 8 && y >= 1 && y < 5; }

std::string number(std::uint32_t v) { return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)}; }

// A screen of 2x2 pixels as Xvfb writes it: blue, green, red and an unused byte.
std::string made_xwd() {
  std::string out;
  for (std::uint32_t v : {104u, 7u, 2u, 24u, 2u, 2u, 0u, 0u, 32u, 0u, 32u, 32u, 8u, 4u, 0xff0000u, 0xff00u, 0xffu, 8u, 1u, 1u, 2u, 2u, 0u, 0u, 0u}) out += number(v);
  out += std::string("Xv\0\0", 4);      // the name of the window, up to the size of the header
  out += std::string(12, '\x55');       // one colour
  for (std::uint32_t v : {0x112233u, 0x445566u, 0x778899u, 0xffffffu}) out += {static_cast<char>(v), static_cast<char>(v >> 8), static_cast<char>(v >> 16), '\0'};
  return out;
}

struct Program {
  TempDir d{"look"};
  project::Config cfg;
  explicit Program(const std::string& command) {
    write(d / "project.ksl", "@project look\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
    write(d / "blocks/app/block.ksl", "@block app\npurpose p\nkind entry\nthread main\n");
    cfg.run_command = command;
    cfg.done_wait_s = 2;
  }
  build::Look look() {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    return build::look_at(*s, cfg);
  }
};

}  // namespace

TEST_CASE("look: a window of one colour is empty, anything drawn in it is something") {
  const auto dark_box = [](int x, int y) { return in_box(x, y) ? kDark : kWhite; };
  CHECK(build::seen_on(picture(12, 8, [](int, int) { return kWhite; }), kWhite) == Seen::Nothing);
  CHECK(build::seen_on(picture(12, 8, dark_box), kWhite) == Seen::Empty);
  CHECK(build::seen_on(picture(12, 8, [&](int x, int y) { return x == 4 && y == 3 ? 0x221a19u : dark_box(x, y); }), kWhite) == Seen::Something);
  CHECK(build::seen_on(picture(12, 8, [&](int x, int y) { return x == 4 && y == 3 ? kWhite : dark_box(x, y); }), kWhite) == Seen::Something);  // white letters
  CHECK(build::seen_on(picture(12, 8, [&](int x, int y) { return in_box(x, y) && !(x > 5 && y > 2) ? kDark : kWhite; }), kWhite) == Seen::Something);  // an L
  CHECK(build::seen_on(picture(12, 8, [](int x, int y) { return x == 3 && y == 3 ? kDark : kWhite; }), kWhite) == Seen::Empty);
  // A page is its whole picture.
  CHECK(build::seen_on(picture(12, 8, [](int, int) { return kWhite; }), std::nullopt) == Seen::Empty);
  CHECK(build::seen_on(picture(12, 8, dark_box), std::nullopt) == Seen::Something);
}

TEST_CASE("look: the picture of a screen is read as the X server writes it") {
  const auto good = build::read_xwd(made_xwd());
  REQUIRE_MESSAGE(good, (good ? "" : good.error().str()));
  CHECK(good->width == 2);
  CHECK(good->height == 2);
  CHECK(good->pixels == std::vector<std::uint32_t>{0x112233, 0x445566, 0x778899, 0xffffff});
  const auto whole = made_xwd();
  CHECK_FALSE(build::read_xwd(std::string_view(whole).substr(0, whole.size() - 1)));
  CHECK_FALSE(build::read_xwd(std::string_view(whole).substr(0, 40)));
  CHECK_FALSE(build::read_xwd(""));
  CHECK_FALSE(build::read_xwd(std::string(400, 'x')));
}

TEST_CASE("look: an exit code of the system is a crash, one of the program is none") {
  CHECK_FALSE(build::crashed_with(0));
  CHECK_FALSE(build::crashed_with(1));
#ifndef _WIN32
  for (int code : {132, 134, 135, 136, 139}) CHECK(build::crashed_with(code));
  for (int code : {126, 127, 130, 137, 143, 255}) CHECK_FALSE(build::crashed_with(code));
#endif
}

TEST_CASE("look: a loading picture before an empty window is no program that shows something") {
  using enum Seen;
  CHECK(build::all_told({Something, Empty, Empty, Empty, Empty, Empty}) == Empty);  // for-birthday: its loading screen, then a dark window
  CHECK(build::all_told({Nothing, Empty, Empty, Empty, Something, Empty}) == Something);  // it blinks, or fades from one screen to the next
  CHECK(build::all_told({Nothing, Nothing, Nothing, Empty, Empty, Something}) == Something);
  CHECK(build::all_told({Nothing, Nothing, Nothing, Nothing}) == Nothing);
  CHECK(build::all_told({Something}) == Something);
  CHECK_FALSE(build::all_told({Nothing, Nothing, Nothing, Empty}));  // it came too late to be judged
  CHECK_FALSE(build::all_told({}));
}

#ifndef _WIN32
TEST_CASE("look: a program that ends, crashes or stays") {
  const auto ends = Program("echo usage: look FILE; exit 2").look();
  CHECK(ends.started);
  CHECK(ends.ended);
  CHECK_FALSE(ends.crashed);
  CHECK(ends.exit_code == 2);
  CHECK(ends.output == "usage: look FILE");
  CHECK_FALSE(ends.window);
  const auto crashes = Program("kill -SEGV $$").look();
  CHECK(crashes.crashed);
  const auto began = std::chrono::steady_clock::now();
  const auto stays = Program("sleep 60").look();
  CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(2 + 3));
  CHECK(stays.started);
  CHECK_FALSE(stays.ended);
  CHECK_FALSE(stays.crashed);
  if (base::find_installed("Xvfb").empty()) {
    MESSAGE("not looked at: ", stays.why);
    return;
  }
  // Xvfb says more than its number when another X server runs already, as the desktop's.
  REQUIRE_MESSAGE(stays.window, stays.why);
  CHECK(*stays.window == Seen::Nothing);
}

TEST_CASE("look: the one program of a project's own build is started, and karkas.toml stays as it is") {
  Program p("");
  write(p.d / "CMakeLists.txt", "project(look CXX)\nadd_executable(game main.cpp)\n");
  CHECK_FALSE(p.look().started);  // nothing is built yet
  std::filesystem::create_directories(p.d / "build");
  std::filesystem::copy_file("/bin/sleep", p.d / "build/game");
  const auto one = p.look();
  CHECK_MESSAGE(one.started, one.why);
  CHECK(one.ended);  // sleep without a number of seconds
  CHECK(one.exit_code == 1);
  CHECK_FALSE(std::filesystem::exists(p.d / "karkas.toml"));
  std::filesystem::copy_file("/bin/sleep", p.d / "build/editor");
  const auto two = p.look();
  CHECK_FALSE(two.started);
  CHECK_MESSAGE(base::contains(two.why, "[project] run_command"), two.why);
}

TEST_CASE("look: a program that dies because there is no screen for it is not called broken") {
  TempDir bin{"look_bin"};
  std::filesystem::create_symlink("/bin/sh", bin / "sh");
  const Env path{"PATH", bin.path().string()};  // no Xvfb there
  const auto look = Program("echo 'GLFW: X11: Failed to open display :7'; for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22; do echo later; done; kill -SEGV $$").look();
  CHECK(look.started);
  CHECK(look.ended);
  CHECK_FALSE(look.crashed);
  CHECK(look.why == "there is no screen for it, and it needs one");
  CHECK(Program("kill -SEGV $$").look().crashed);
}
#endif

TEST_CASE("look: a program of any language that dies of an error of its own at the start crashes") {
#ifndef _WIN32
  const auto said = [](const std::string& text, int code = 1) { return Program("cat <<'END'\n" + text + "\nEND\nexit " + std::to_string(code)).look(); };
  CHECK(said("Traceback (most recent call last):\n  File \"app.py\", line 1, in <module>\nNameError: name 'draw' is not defined").crashed);
  CHECK_FALSE(said("Traceback (most recent call last):\nValueError: x", 0).crashed);  // told, and it went on
  CHECK_FALSE(said("usage: app.py FILE", 2).crashed);
  const auto asks = said("Your name: Traceback (most recent call last):\n  File \"app.py\", line 1, in <module>\nEOFError: EOF when reading a line");
  CHECK_FALSE(asks.crashed);  // nobody answers it here
  CHECK_MESSAGE(base::contains(asks.why, "answer"), asks.why);
#endif
  for (const char* dead : {"thread 'main' panicked at src/main.rs:2:5:\nindex out of bounds", "panic: runtime error: index out of range [3]\n\ngoroutine 1 [running]:",
                           "/x/app.js:1\ndraw();\n^\n\nReferenceError: draw is not defined\n    at Object.<anonymous> (/x/app.js:1:1)\n\nNode.js v22.1.0",
                           "Exception in thread \"main\" java.lang.NullPointerException\n\tat App.main(App.java:3)", "app.rb:1:in '<main>': undefined local variable or method 'draw' (NameError)"}) {
    CHECK_MESSAGE(build::died_of_an_error(dead), dead);
  }
  for (const char* fine : {"", "usage: app FILE", "error: no such file: level.txt", "do not panic", "Node.js v18 or newer is needed"}) CHECK_FALSE_MESSAGE(build::died_of_an_error(fine), fine);
}

TEST_CASE("look: a program nobody may start, and none to start") {
  Program p("exit 0");
  p.cfg.done_start = false;
  const auto off = p.look();
  CHECK_FALSE(off.started);
  CHECK(off.why == "[done] start = false");
  Program none("");
  const auto l = none.look();
  CHECK_FALSE(l.started);
  CHECK_FALSE(l.why.empty());
}
