#include <doctest/doctest.h>

#include "kk/base/text.hpp"
#include "kk/project/roles.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

std::vector<std::string> names(const project::Roles& r) {
  std::vector<std::string> out;
  for (const auto& role : r.all) out.push_back(role.name);
  return out;
}

const std::vector<std::string> kSix = {"architect", "worker", "tester", "checker", "finder", "designer"};

}  // namespace

TEST_CASE("roles: six come with Karkas and say what they are for, may change and give back") {
  test::TempDir d;
  const auto r = project::roles_of(d.path());
  REQUIRE(names(r) == kSix);
  CHECK(r.problems.empty());
  std::vector<std::string> edits;
  for (const auto& role : r.all) {
    CAPTURE(role.name);
    edits.push_back(role.edits);
    CHECK(role.what.size() > 30);
    CHECK_FALSE(base::contains(role.what, "\n"));
    CHECK_FALSE(role.what.ends_with('.'));
    CHECK(base::contains(role.text, "\nGive back: "));
    CHECK_FALSE(role.text.starts_with("---"));
    CHECK(role.file.empty());
    const auto one = project::role_named(d.path(), role.name);
    REQUIRE(one);
    CHECK(one->text == role.text);
  }
  CHECK(edits == std::vector<std::string>{"cards", "block", "tests", "tests", "none", "none"});
}

TEST_CASE("roles: a role of the project stands on another one") {
  test::TempDir d;
  test::write(d / ".karkas/roles/money.md", "---\nfor: checks every sum of money\nbase: tester\n---\nA float in a sum is a fault.\n");
  test::write(d / ".karkas/roles/euro.md", "---\nfor: checks sums in euro\nbase: money\nedits: none\n---\nTwo decimals.\n");
  test::write(d / ".karkas/roles/notes.txt", "no role\n");
  const auto r = project::roles_of(d.path());
  auto all = kSix;
  all.insert(all.end(), {"euro", "money"});
  REQUIRE(names(r) == all);
  CHECK(r.problems.empty());
  const auto& tester = r.all[2];
  const auto& euro = r.all[6];
  const auto& money = r.all[7];
  CHECK(money.what == "checks every sum of money");
  CHECK(money.edits == "tests");  // as the one it stands on
  CHECK(money.file == ".karkas/roles/money.md");
  CHECK(money.base == "tester");
  CHECK(money.text.starts_with(tester.text));
  CHECK(money.text.ends_with("\nA float in a sum is a fault.\n"));
  CHECK(euro.edits == "none");
  CHECK(euro.text.starts_with(money.text));
  CHECK(euro.text.ends_with("\nTwo decimals.\n"));
}

TEST_CASE("roles: one with the name of a role of Karkas adds to it or takes its place") {
  test::TempDir d;
  const auto before = project::role_named(d.path(), "tester")->text;
  test::write(d / ".karkas/roles/tester.md", "---\nbase: tester\n---\nWe use pytest.\n");
  auto r = project::roles_of(d.path());
  CHECK(names(r) == kSix);
  CHECK(r.problems.empty());
  CHECK(r.all[2].text.starts_with(before));
  CHECK(r.all[2].text.ends_with("\nWe use pytest.\n"));
  CHECK(r.all[2].what == project::roles_of(d / "nowhere").all[2].what);  // for: of the one it stands on
  CHECK(r.all[2].file == ".karkas/roles/tester.md");
  test::write(d / ".karkas/roles/tester.md", "---\nfor: runs our own test program\nedits: none\n---\nOnly run it.\n");
  r = project::roles_of(d.path());
  CHECK(names(r) == kSix);
  CHECK(r.all[2].text == "Only run it.\n");
  CHECK(r.all[2].edits == "none");
}

TEST_CASE("roles: a file that is no role is named and disturbs no other") {
  test::TempDir d;
  const auto file = [&](const std::string& name, const std::string& text) { test::write(d / ".karkas/roles" / name, text); };
  file("lost.md", "---\nfor: x\nbase: testr\n---\ntext\n");
  file("a.md", "---\nbase: b\n---\ntext\n");
  file("b.md", "---\nbase: a\n---\ntext\n");
  file("empty.md", "\n");
  file("My Role.md", "text\n");
  file("odd.md", "---\nedits: everything\n---\ntext\n");
  file("strong.md", "---\nfor: x\nmodel: opus\n---\ntext\n");
  file("on_odd.md", "---\nbase: odd\n---\ntext\n");
  file("open.md", "---\nfor: x\n");
  file("good.md", "Look at the colours.\n");
  const auto r = project::roles_of(d.path());
  auto all = kSix;
  all.emplace_back("good");
  CHECK(names(r) == all);
  const auto said = base::join(r.problems, "\n");
  INFO(said);
  CHECK(r.problems.size() == 9);
  for (const char* p : {".karkas/roles/lost.md: there is no role testr to stand on", ".karkas/roles/a.md: it stands on itself", ".karkas/roles/b.md: it stands on itself",
                        ".karkas/roles/empty.md: it says nothing", ".karkas/roles/My Role.md: a role is named with small letters, digits, - and _",
                        ".karkas/roles/odd.md: edits is block, tests, cards or none, not everything", ".karkas/roles/strong.md: a head has for, base and edits, not model",
                        ".karkas/roles/open.md: the head begins with --- and does not end with one"}) {
    CHECK_MESSAGE(base::contains(said, p), p);
  }
  const auto lost = project::role_named(d.path(), "lost");
  REQUIRE_FALSE(lost);
  CHECK(base::contains(lost.error().message, "there is no role testr"));
  const auto nobody = project::role_named(d.path(), "testr");
  REQUIRE_FALSE(nobody);
  CHECK(nobody.error().message == "no role testr: architect, worker, tester, checker, finder, designer, good");
}

TEST_CASE("roles: a broken file with the name of a role of Karkas takes that role away, else its rules would be missing without a word") {
  test::TempDir d;
  test::write(d / ".karkas/roles/tester.md", "---\nbase: tester\nmodel: opus\n---\nWhole cents.\n");
  const auto r = project::roles_of(d.path());
  CHECK(names(r) == std::vector<std::string>{"architect", "worker", "checker", "finder", "designer"});
  CHECK(r.broken == std::vector<std::string>{"tester"});
  const auto tester = project::role_named(d.path(), "tester");
  REQUIRE_FALSE(tester);
  CHECK(tester.error().message == ".karkas/roles/tester.md: a head has for, base and edits, not model");
}

TEST_CASE("roles: what is no text and what is too long is named") {
  test::TempDir d;
  const auto file = [&](const std::string& name, const std::string& text) { test::write(d / ".karkas/roles" / name, text); };
  file("win.md", "\xD1\xF3\xEC\xEC\xE0\n");                              // cp1251
  file("wide.md", std::string("\xFF\xFE#\0 \0", 6));                      // UTF-16 of the Windows editor
  file("wide_plain.md", std::string("#\0 \0a\0", 6));                      // the same without its mark
  file("cut.md", "\xD0");
  file("good.md", "Сумма: 1 €, 𝄞\n");
  file("long.md", "x\n" + std::string(70 * 1024, 'y') + "\n");
  const auto r = project::roles_of(d.path());
  CHECK(r.all.size() == kSix.size() + 1);
  const auto said = base::join(r.problems, "\n");
  INFO(said);
  for (const char* p : {"win.md: it is no UTF-8 text, save it as UTF-8", "wide.md: it is no UTF-8 text, save it as UTF-8", "wide_plain.md: it is no UTF-8 text, save it as UTF-8",
                        "cut.md: it is no UTF-8 text, save it as UTF-8", "long.md: it has 71 KB, a role has at most 64: a subagent reads all of it before it begins"}) {
    CHECK_MESSAGE(base::contains(said, p), p);
  }
}

TEST_CASE("roles: the file that stands on itself is the one that is named") {
  test::TempDir d;
  const auto file = [&](const std::string& name, const std::string& base) { test::write(d / ".karkas/roles" / (name + ".md"), "---\nbase: " + base + "\n---\nx\n"); };
  file("one", "two");
  file("two", "three");
  file("three", "one");
  file("outside", "one");
  const auto said = base::join(project::roles_of(d.path()).problems, "\n");
  INFO(said);
  CHECK(base::contains(said, "roles/one.md: it stands on itself"));
  CHECK(base::contains(said, "roles/three.md: it stands on itself"));
  CHECK(base::contains(said, "roles/outside.md: one, on which it stands, stands on itself"));
}

TEST_CASE("roles: a file of any editor is read") {
  test::TempDir d;
  test::write(d / ".karkas/roles/win.md", "\xEF\xBB\xBF---\r\nFor : a \"name\": with signs\r\nbase:\r\n\r\n---\r\nOne.\r\n---\r\nTwo.\r\n");
  test::write(d / ".karkas/roles/plain.md", "\n# The painter\nPaints every wall.\n\n    paint(wall);  \n  - twice\n");
  const auto r = project::roles_of(d.path());
  INFO(base::join(r.problems, "\n"));
  REQUIRE(r.all.size() == 8);
  const auto& plain = r.all[6];
  const auto& win = r.all[7];
  CHECK(win.what == "a \"name\": with signs");
  CHECK(win.text == "One.\n---\nTwo.\n");
  CHECK(win.edits == "block");
  CHECK(plain.what == "The painter");
  CHECK(plain.text == "# The painter\nPaints every wall.\n\n    paint(wall);  \n  - twice\n");
}

TEST_CASE("roles: what a subagent reads about itself is whole") {
  const project::Role r{.name = "money", .what = "counts", .edits = "tests", .text = "Whole cents.\n"};
  const auto t = project::role_text(r);
  CHECK(base::contains(t, "MCP server \"karkas\""));
  CHECK(base::contains(t, "`karkas test <block>`, `karkas check`"));
  CHECK(base::contains(t, "kk_done is for the chat that gave you the task"));  // the guide of the project asks everybody for it
  CHECK(base::contains(t, "\nYour role: money, counts.\nWhole cents.\n\nYou may change: the tests of the block, nothing else.\n"));
}
