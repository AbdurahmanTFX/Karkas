#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("polyglot: init writes the languages it finds, the C++ build lines only for C++") {
  test::TempDir d;
  auto root = d.path() / "hypr";
  test::write(root / "a.sh", "echo a\n");
  test::write(root / "b.sh", "echo b\n");
  test::write(root / "conf.lua", "x = 1\n");
  test::write(root / "build" / "gen.py", "print(1)\n");  // a build tree does not count
  auto r = edit::init_project(root);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->existing_code);
  auto project = test::read(root / "project.ksl");
  CHECK(base::contains(project, "lang    bash lua\n"));
  CHECK_FALSE(base::contains(project, "cmake-ninja"));
  CHECK_FALSE(std::filesystem::exists(root / "cmake" / "user.cmake"));
}

TEST_CASE("init: the language an idea names is the language of the project (ADR 0123)") {
  using Pair = std::pair<std::string, std::string>;
  for (const auto& [idea, lang] : {
           Pair{"Трекер привычек на Python", "python"}, Pair{"habit tracker in python", "python"}, Pair{"бот на питоне", "python"},
           Pair{"игра на C++", "cpp"}, Pair{"игра на с++, быстрая", "cpp"}, Pair{"a game in C++.", "cpp"},
           Pair{"service in Golang", "go"}, Pair{"сервис на Go", "go"}, Pair{"СЕРВИС НА GO", "go"}, Pair{"a tool written in Rust", "rust"},
           Pair{"сайт на JavaScript", "javascript"}, Pair{"скрипт на js", "javascript"}, Pair{"a C# editor", "csharp"},
           // Words that are no language here, two of them, none.
           Pair{"let it go", ""}, Pair{"a shop for rust removal", ""}, Pair{"a go board", ""}, Pair{"Python or Rust", ""}, Pair{"Rust or Python", ""},
           Pair{"python server with a javascript page", ""}, Pair{"a page about cats", ""}, Pair{"vitamin C tracker", ""}, Pair{"", ""},
       }) {
    CHECK_MESSAGE(edit::lang_in_idea(idea) == lang, idea);
  }
  test::TempDir d;
  const auto langs = [&](const std::string& name, const std::string& idea, const std::string& lang) {
    REQUIRE(edit::init_project(d / name, idea, edit::ProjectKind::Auto, lang, edit::InitOptions{.write_claude = false}));
    return test::read(d / name / "project.ksl") + test::read(d / name / "karkas.toml");
  };
  const auto named = langs("named", "habit tracker in python", "");
  CHECK_MESSAGE(base::contains(named, "lang    python\n"), named);
  CHECK_MESSAGE(base::contains(named, "command = \"pytest\""), named);
  CHECK(base::contains(langs("chosen", "habit tracker in python", "go"), "lang    go\n"));  // said on its own goes first
  CHECK(base::contains(langs("open", "habit tracker in python", "auto"), "lang    auto\n"));
  CHECK(base::contains(langs("none", "habit tracker", ""), "lang    auto\n"));
}

TEST_CASE("init: a project in lang auto takes the language somebody names, before there is any code (ADR 0123)") {
  test::TempDir d;
  REQUIRE(edit::init_project(d / "open", "", edit::ProjectKind::Auto, "", edit::InitOptions{.write_claude = false}));
  const auto r = edit::settle_auto_lang(d / "open", {"javascript", "html", "css"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->test_command == "node --test");
  CHECK(base::contains(test::read(d / "open/project.ksl"), "lang    javascript html css\n"));
  const auto again = edit::settle_auto_lang(d / "open", {"python"});  // it has one now
  REQUIRE(again);
  CHECK(again->langs.empty());
  CHECK(base::contains(test::read(d / "open/project.ksl"), "lang    javascript html css\n"));
}
