#include <doctest/doctest.h>

#include "kk/project/now.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using Lines = std::vector<std::string>;

namespace {
project::NowNotes notes(const std::filesystem::path& root) {
  auto n = project::load_now(root);
  REQUIRE(n);
  return *n;
}
void add(const std::filesystem::path& root, const project::NowNotes& n) { REQUIRE(project::note_now(root, n)); }
}  // namespace

TEST_CASE("now: a project without notes has none") {
  test::TempDir d{"now"};
  CHECK(notes(d.path()).empty());
  CHECK(notes(d.path()).since == 0);
}

TEST_CASE("now: lines are added one at a time and read back, next is only the last one") {
  test::TempDir d{"now"};
  add(d.path(), {.decided = {"без интернета"}});
  add(d.path(), {.tried = {"ES modules: a page opened as a file # does not load them"}, .next = "theme: dark colors"});
  add(d.path(), {.decided = {"styles only in theme"}, .next = "theme: then kk_check"});
  auto n = notes(d.path());
  CHECK(n.decided == Lines{"без интернета", "styles only in theme"});
  CHECK(n.tried == Lines{"ES modules: a page opened as a file # does not load them"});
  CHECK(n.next == "theme: then kk_check");
  CHECK(n.since > 0);
  CHECK(test::read(project::now_file(d.path())).starts_with("@now\n"));
}

TEST_CASE("now: a finished task takes its next step and what was tried with it, the decisions stay") {
  test::TempDir d{"now"};
  add(d.path(), {.decided = {"one HTML file"}, .tried = {"old way"}, .next = "colors"});
  add(d.path(), {.done = {"dark theme"}});
  auto n = notes(d.path());
  CHECK(n.decided == Lines{"one HTML file"});
  CHECK(n.tried.empty());
  CHECK(n.next.empty());
  CHECK(n.done == Lines{"dark theme"});
  // Lines given together with `done` belong to the work after it.
  add(d.path(), {.tried = {"new way"}, .done = {"gallery"}, .next = "tests of the gallery"});
  n = notes(d.path());
  CHECK(n.tried == Lines{"new way"});
  CHECK(n.next == "tests of the gallery");
  CHECK(n.done == Lines{"dark theme", "gallery"});
}

TEST_CASE("now: the file stays small: old lines drop out, long ones are cut, a repeated one is not kept twice") {
  test::TempDir d{"now"};
  for (int i = 1; i <= 12; ++i) add(d.path(), {.decided = {"d" + std::to_string(i)}, .done = {"t" + std::to_string(i)}});
  add(d.path(), {.decided = {"d9"}});
  auto n = notes(d.path());
  CHECK(n.decided == Lines{"d5", "d6", "d7", "d8", "d10", "d11", "d12", "d9"});
  CHECK(n.done == Lines{"t10", "t11", "t12"});
  std::string longest;
  for (int i = 0; i < 300; ++i) longest += "ж";
  add(d.path(), {.next = "two\n  lines\tof text"});
  CHECK(notes(d.path()).next == "two lines of text");
  add(d.path(), {.next = longest});
  auto cut = notes(d.path()).next;
  CHECK(cut.size() <= project::kNowLineBytes);
  CHECK(cut.starts_with("жж"));
  CHECK(cut.ends_with("ж..."));
}

TEST_CASE("now: nothing but spaces is no line, and lines the program does not know are passed over") {
  test::TempDir d{"now"};
  CHECK_FALSE(project::note_now(d.path(), {.decided = {"  "}, .next = " \n"}));
  CHECK_FALSE(std::filesystem::exists(project::now_file(d.path())));
  test::write(project::now_file(d.path()), "@now\r\n# by hand\r\ndecided  by hand  \r\nmood good\r\nnext\r\n");
  auto n = notes(d.path());
  CHECK(n.decided == Lines{"by hand"});
  CHECK(n.next.empty());
}
