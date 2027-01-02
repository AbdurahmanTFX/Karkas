#include <doctest/doctest.h>

#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"

using namespace kk;

namespace {
std::string lang_id(const char* file) {
  const auto* l = project::language_of(file);
  return l == nullptr ? std::string("-") : l->id;
}
}  // namespace

TEST_CASE("lang: languages by file name (ADR 0051)") {
  CHECK(lang_id("src/mix.cpp") == "cpp");
  CHECK(lang_id("include/ring.h") == "cpp");
  CHECK(lang_id("app/main.py") == "python");
  CHECK(lang_id("web/App.TSX") == "typescript");
  CHECK(lang_id("types/index.d.ts") == "typescript");
  CHECK(lang_id("cmd/server/main.go") == "go");
  CHECK(lang_id("src/lib.rs") == "rust");
  CHECK(lang_id("MyScripts/ws-navigate.sh") == "bash");
  CHECK(lang_id("hyprland.lua") == "lua");
  CHECK(lang_id("README.md") == "-");
  CHECK(lang_id("hypridle.conf") == "-");
  CHECK(lang_id("Makefile") == "-");
  CHECK(project::is_code_file("a/b.kt"));
  CHECK_FALSE(project::is_code_file("a/b.txt"));
}

TEST_CASE("lang: interface and contract files") {
  CHECK(project::is_interface_file("include/ring.hpp"));
  CHECK_FALSE(project::is_interface_file("src/ring.cpp"));
  CHECK(project::is_interface_file("stubs/ring.pyi"));
  CHECK(project::is_interface_file("types/index.d.ts"));
  CHECK_FALSE(project::is_interface_file("src/index.ts"));
  CHECK(project::is_interface_file("lib/ring.mli"));
  // A C++ source is implementation; a file of a language without headers is its own contract.
  CHECK(project::is_contract_file("include/ring.hpp"));
  CHECK_FALSE(project::is_contract_file("src/ring.cpp"));
  CHECK(project::is_contract_file("app/ring.py"));
  CHECK(project::is_contract_file("pkg/ring/ring.go"));
  CHECK(project::is_contract_file("scripts/run.sh"));
  CHECK_FALSE(project::is_contract_file("notes.txt"));
}

TEST_CASE("lang: ids and aliases") {
  REQUIRE(project::language_by_id("c") != nullptr);
  CHECK(project::language_by_id("c")->id == "cpp");
  CHECK(project::language_by_id("sh")->id == "bash");
  CHECK(project::language_by_id("Python")->id == "python");
  CHECK(project::language_by_id("cobol") == nullptr);
}

TEST_CASE("lang: a project names several languages, lang without a known word means C/C++") {
  auto p = project::parse_project_text("@project hypr\nlang    cpp bash lua python\n", "project.ksl");
  REQUIRE(p);
  CHECK(p->lang.value == "cpp bash lua python");
  CHECK(project::write_project(*p) == "@project hypr\nlang    cpp bash lua python\n");
  auto langs = project::project_languages(*p);
  REQUIRE(langs.size() == 4);
  CHECK(langs[1]->id == "bash");
  CHECK(project::is_project_code(*p, "MyScripts/x.sh"));
  CHECK(project::is_project_code(*p, "MyScripts/x.cpp"));
  CHECK_FALSE(project::is_project_code(*p, "web/x.ts"));

  auto old = project::parse_project_text("@project old\nlang    cpp\n", "project.ksl");
  REQUIRE(old);
  CHECK(project::is_project_code(*old, "src/a.cc"));
  CHECK_FALSE(project::is_project_code(*old, "tools/gen.py"));
  project::Project none;
  CHECK(project::project_languages(none).front()->id == "cpp");

  CHECK_FALSE(project::parse_project_text("@project x\nlang    cpp Python!\n", "project.ksl"));
}

TEST_CASE("lang: where the files of a block lie (ADR 0086)") {
  auto project = [](const std::string& lang) {
    project::Project p;
    p.lang.value = lang;
    return p;
  };
  for (const char* l : {"javascript", "python", "html css javascript", "html css", "go rust"}) CHECK_MESSAGE(project::flat_blocks(project(l)), l);
  for (const char* l : {"", "cpp", "c", "cpp python", "auto", "notes"}) CHECK_FALSE_MESSAGE(project::flat_blocks(project(l)), l);
  CHECK(project::is_page_project(project("javascript html css")));
  CHECK_FALSE(project::is_page_project(project("javascript")));
  CHECK_FALSE(project::is_page_project(project("javascript css")));  // a stylesheet alone is no page
  CHECK_FALSE(project::is_page_project(project("python html css")));  // the pages of a server
  CHECK_FALSE(project::is_page_project(project("typescript html")));  // a build step makes the scripts
}

TEST_CASE("lang: where a regular expression of JavaScript and a raw string end") {
  const auto& js = *project::language_by_id("javascript");
  const std::string rule = "x = /[/`]/g;";
  CHECK(project::regex_end(js, rule, 4, rule.substr(0, 4)) == 10);
  CHECK(project::regex_end(js, "a / b / c", 2, "a ") == 2);  // it divides
  CHECK(project::regex_end(*project::language_by_id("cpp"), rule, 4, rule.substr(0, 4)) == 4);
  using Span = std::pair<std::size_t, std::size_t>;
  const auto raw = [](const char* lang, const std::string& text) { return project::raw_string(*project::language_by_id(lang), text, text.find('"') == std::string::npos ? text.find('`') : text.find('"')); };
  CHECK(raw("cpp", "a(u8R\"x()\")x\");") == Span(2, 13));
  CHECK(raw("cpp", "a(\"(b)\");") == Span(2, 2));
  CHECK(raw("rust", "br##\"a\"#\"##;") == Span(0, 11));
  CHECK(raw("csharp", "$@\"a\"\"b\";") == Span(0, 8));
  CHECK(raw("go", "x(`\\`)") == Span(2, 5));
}
