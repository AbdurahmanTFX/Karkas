#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <vector>

#include "undo.hpp"

namespace {

undo::History<std::string> typed(const std::string& letters, std::size_t limit = 100) {
  undo::History<std::string> h("", limit);
  for (std::size_t n = 1; n <= letters.size(); ++n) h.push(letters.substr(0, n));
  return h;
}

}  // namespace

TEST_CASE("undo.G1 undo brings back each state in turn") {
  auto h = typed("abc");
  CHECK(h.state() == "abc");
  CHECK(h.undo() == "ab");
  CHECK(h.undo() == "a");
  CHECK(h.state() == "a");
  using Picture = std::shared_ptr<const std::vector<int>>;  // any type
  const auto first = std::make_shared<const std::vector<int>>(3, 1);
  undo::History<Picture> pictures(first);
  pictures.push(std::make_shared<const std::vector<int>>(3, 2));
  CHECK(pictures.undo().value() == first);
}

TEST_CASE("undo.G1 redo goes the way forth") {
  auto h = typed("abc");
  h.undo();
  h.undo();
  CHECK(h.redo() == "ab");
  CHECK(h.redo() == "abc");
  CHECK(h.state() == "abc");
}

TEST_CASE("undo.G1 at the end nothing happens") {
  auto h = typed("a");
  CHECK_FALSE(h.redo());
  CHECK(h.state() == "a");
  CHECK(h.undo() == "");
  CHECK_FALSE(h.undo());
  CHECK(h.state() == "");
  CHECK(h.redo() == "a");
}

TEST_CASE("undo.G2 a new state drops what was undone") {
  auto h = typed("abc");
  h.undo();
  h.undo();
  h.push("ax");
  CHECK_FALSE(h.redo());
  CHECK(h.state() == "ax");
  CHECK(h.undo() == "a");
  CHECK(h.redo() == "ax");
}

TEST_CASE("undo.G3 the oldest step goes when there are too many") {
  auto h = typed("abcd", 2);
  CHECK(h.undo() == "abc");
  CHECK(h.undo() == "ab");
  CHECK_FALSE(h.undo());
  int steps = 0;
  auto usual = typed(std::string(150, 'x'));
  while (usual.undo()) ++steps;
  CHECK(steps == 100);
}
