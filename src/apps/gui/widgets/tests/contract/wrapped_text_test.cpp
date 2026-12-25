// The text of a field whose lines wrap while typing (docs/adr/0071).
#include <doctest/doctest.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kk/gui/wrapped_text.hpp"

using namespace kk::gui;

namespace {

// Lines of at most `n` bytes, broken after a space where there is one.
ui::WrappedText::Breaks every(std::size_t n) {
  return [n](std::string_view s) {
    std::vector<std::size_t> out;
    std::size_t from = 0;
    while (true) {
      auto nl = s.find('\n', from);
      auto end = nl == std::string_view::npos ? s.size() : nl;
      if (end - from <= n) {
        if (nl == std::string_view::npos) return out;
        from = nl + 1;
        continue;
      }
      auto sp = s.rfind(' ', from + n);
      from = sp == std::string_view::npos || sp < from ? from + n : sp + 1;
      out.push_back(from);
    }
  };
}

}  // namespace

TEST_CASE("message box: lines wrap while typing and the text stays without the breaks") {
  ui::WrappedText t;
  auto w = every(10);
  t.set("one two three four", w);
  CHECK(t.text() == "one two three four");
  CHECK(t.shown() == "one two \nthree four");
  CHECK(t.lines() == 2);
  // Typing at the end: the cursor goes on.
  ui::WrappedText::Cursor c{20, 20, 20};
  std::string now = t.shown() + "!";
  c = {now.size(), now.size(), now.size()};
  CHECK(t.update(now, c, w));
  CHECK(t.text() == "one two three four!");
  CHECK(t.shown() == "one two \nthree \nfour!");
  CHECK(c.at == t.shown().size());
  // Letters in the first line: they still fit, then they push its last word on.
  now = "one X two \nthree \nfour!";
  c = {6, 6, 6};
  CHECK_FALSE(t.update(now, c, w));
  CHECK(t.text() == "one X two three four!");
  now = "one XYZ two \nthree \nfour!";
  c = {8, 8, 8};
  CHECK(t.update(now, c, w));
  CHECK(t.shown() == "one XYZ \ntwo three \nfour!");
  CHECK(c.at == 9);  // before "two", on its line
  now = "one X two \nthree \nfour!";
  t.set("one X two three four!", w);
  // Nothing changed: nothing to put back, the cursor may stand at the end of a wrapped line.
  c = {9, 9, 9};
  now = t.shown();
  CHECK_FALSE(t.update(now, c, w));
  CHECK(c.at == 9);
  // A line break of the user stays.
  t.set("a\nb", w);
  CHECK(t.shown() == "a\nb");
  CHECK(t.part(0, 3) == "a\nb");
  t.set("one two three four", w);
  CHECK(t.part(4, 14) == "two three");  // copied without the break
}

TEST_CASE("message box: Backspace and Delete at a wrapped line take the character next to the break") {
  ui::WrappedText t;
  auto w = every(10);
  const std::string word = "\xD0\xBC\xD0\xB8\xD1\x80";  // three letters of two bytes
  t.set("one two three", w);
  REQUIRE(t.shown() == "one two \nthree");
  // Backspace at the start of "three": the space before it goes.
  ui::WrappedText::Cursor c{9, 9, 9};
  REQUIRE_FALSE(t.update(t.shown(), c, w));
  c = {8, 8, 8};
  CHECK(t.update("one two three", c, w));
  CHECK(t.text() == "one twothree");
  // Delete at the end of the first line: the first letter of the next one goes, all its bytes.
  t.set("one two " + word + word, every(12));
  REQUIRE(t.shown() == "one two \n" + word + word);
  c = {8, 8, 8};
  REQUIRE_FALSE(t.update(t.shown(), c, every(12)));
  (void)t.update("one two " + word + word, c, every(12));
  CHECK(t.text() == "one two " + (word + word).substr(2));
}
