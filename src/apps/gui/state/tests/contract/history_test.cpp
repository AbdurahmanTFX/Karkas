#include <doctest/doctest.h>

#include <string>

#include "kk/gui/history.hpp"

using namespace kk;

TEST_CASE("history: Undo gives the states before the changes, the newest first, and keeps at most its cap") {
  gui::History<std::string> h(3);
  CHECK(h.empty());
  CHECK_FALSE(h.undo());
  for (const char* s : {"a", "ab", "abc", "abcd"}) h.push(s);
  CHECK(h.size() == 3);  // "a" went: the oldest
  CHECK(*h.undo() == "abcd");
  CHECK(*h.undo() == "abc");
  CHECK(*h.undo() == "ab");
  CHECK_FALSE(h.undo());
  h.push("x");
  h.clear();
  CHECK(h.empty());
}
