// Projects outside C/C++ and web pages (docs/adr/0086): their files lie in the folders of the blocks, the generated
// skeletons open in a browser as they are, and the types of their cards are checked as far as the language knows types.
#include <doctest/doctest.h>

#include <algorithm>

#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/text.hpp"
#include "kk/index/index.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Web {
  test::TempDir d{"web"};
  explicit Web(const std::string& lang = "html css javascript") {
    test::write(d / "project.ksl", "@project pigs\nlang    " + lang + "\nidea    a page about pigs\n");
    card("app", "kind entry\nthread ui\ncall ui.gallery:render\ncall content:texts\nuse theme\n");
    card("ui", "kind group\n");
    card("ui.gallery", "kind leaf\nthread ui\nin items Texts from=content:list\nfn render(root, items) -> void\nuse shared.types\n");
    card("content", "kind leaf\nthread any\nout list Texts\nfn texts() -> Texts\nuse shared.types\n");
    card("theme", "kind shared\nthread ui\nnote the stylesheet of the whole page\n");
    card("shared", "kind group\n");
    card("shared.types", "kind shared\nthread any\nout list Texts\n");
  }
  void card(const std::string& id, const std::string& lines) {
    test::write(d / ("blocks/" + core::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines);
  }
  core::Schema schema() {
    auto s = core::load_schema(d.path());
    REQUIRE(s);
    return *s;
  }
  [[nodiscard]] std::string file(const std::string& p) const { return test::read(d / p); }
  std::vector<core::Issue> issues(std::string_view code) {
    std::vector<core::Issue> out;
    for (auto& i : code::check_drift(schema())) {
      if (code.empty() || i.code == code) out.push_back(i);
    }
    return out;
  }
};

std::size_t at(const std::string& text, std::string_view what) {
  const auto p = text.find(what);
  CHECK_MESSAGE(p != std::string::npos, what << " is not in:\n" << text);
  return p;
}

}  // namespace

TEST_CASE("web: the skeletons of a page are classic scripts the page loads in the order of the links") {
  Web w;
  auto g = code::write_skel(w.schema(), "all");
  REQUIRE(g);
  std::vector<std::string> want = {"blocks/app/app.js",         "blocks/app/index.html", "blocks/content/content.js", "blocks/shared/types/types.js",
                                   "blocks/theme/theme.css",    "blocks/ui/gallery/gallery.js"};
  auto got = g->written;
  std::sort(got.begin(), got.end());
  CHECK(got == want);
  const auto page = w.file("blocks/app/index.html");
  CHECK_MESSAGE(core::contains(page, "karkas:skeleton"), page);
  at(page, "<meta charset=\"utf-8\">");
  at(page, "<title>pigs</title>");
  at(page, "<link rel=\"stylesheet\" href=\"../theme/theme.css\">");
  const auto content = at(page, "<script src=\"../content/content.js\"></script>");
  const auto gallery = at(page, "<script src=\"../ui/gallery/gallery.js\"></script>");
  const auto app = at(page, "<script src=\"app.js\"></script>");
  CHECK(content < gallery);
  CHECK(gallery < app);
  CHECK_FALSE(core::contains(page, "types.js"));  // it has nothing to run
  const auto js = w.file("blocks/ui/gallery/gallery.js");
  at(js, "var ui_gallery = {");
  at(js, "render: function (root, items) {");
  at(js, "@param {Texts} items");
  at(js, "if (typeof module !== \"undefined\") module.exports = ui_gallery;");
  CHECK_FALSE(core::contains(js, "export function"));
  at(w.file("blocks/shared/types/types.js"), "@typedef {Object} Texts");
  for (const auto& i : w.issues("")) CHECK_MESSAGE(i.severity != 'E', i.str());

  auto again = code::write_skel(w.schema(), "all");
  REQUIRE(again);
  CHECK(again->written.empty());
}

TEST_CASE("web: a name the browser keeps for itself is not the global of a block") {
  Web w;
  w.card("history", "kind leaf\nthread any\nfn list() -> Texts\n");
  REQUIRE(code::write_skel(w.schema(), "history"));
  at(w.file("blocks/history/history.js"), "var history_block = {");
  CHECK(code::script_global("ui.gallery") == "ui_gallery");
  CHECK(code::script_global("name") == "name_block");
}

TEST_CASE("web: a project that is no page gets modules whose functions have the parameters of the card") {
  Web w("javascript");
  REQUIRE(code::write_skel(w.schema(), "ui.gallery"));
  const auto js = w.file("blocks/ui/gallery/gallery.js");
  at(js, "export function render(root, items) {");
  Web p("python");
  REQUIRE(code::write_skel(p.schema(), "ui.gallery"));
  at(p.file("blocks/ui/gallery/gallery.py"), "def render(root, items):");
}

TEST_CASE("web: a page that has its own files gets no skeleton beside them") {
  Web w;
  test::write(w.d / "blocks/theme/look.css", "body {}\n");
  test::write(w.d / "blocks/app/start.html", "<p>hello</p>\n");
  auto g = code::write_skel(w.schema(), "all");
  REQUIRE(g);
  CHECK(std::none_of(g->written.begin(), g->written.end(),
                     [](const std::string& f) { return f.starts_with("blocks/theme/") || f.starts_with("blocks/app/"); }));
}

TEST_CASE("drift D03: JSDoc typedefs declare the types of a script, an unknown one is a warning there (ADR 0086)") {
  Web w("javascript");
  test::write(w.d / "blocks/shared/types/types.js", "/**\n * @typedef {Object} Texts\n * @property {string} id\n */\n");
  test::write(w.d / "blocks/content/content.js", "export function texts() { return []; }\n");
  test::write(w.d / "blocks/ui/gallery/gallery.js", "export function render(root, items) {}\n");
  CHECK(w.issues("D03").empty());
  test::write(w.d / "blocks/shared/types/types.js", "// nothing yet\n");
  const auto d = w.issues("D03");
  REQUIRE_FALSE(d.empty());
  for (const auto& i : d) CHECK_MESSAGE(i.severity == 'W', i.str());
}

TEST_CASE("drift D08: outside C/C++ any test of a block counts (ADR 0086)") {
  Web w;
  test::write(w.d / "blocks/content/tests/unit/content.test.js", "require('../../content.js');\n");
  const auto d = w.issues("D08");
  CHECK(std::none_of(d.begin(), d.end(), [](const core::Issue& i) { return i.block == "content"; }));
  CHECK(std::any_of(d.begin(), d.end(), [](const core::Issue& i) { return i.block == "ui.gallery"; }));
}

TEST_CASE("drift D04: a classic script is asked only whether the name of a card's function is in it at all (ADR 0086)") {
  Web w;
  test::write(w.d / "blocks/content/content.js",
              "/** @typedef {{id: string}} Texts */\nvar content = (function () {\n  function texts() { return []; }\n  return { texts: texts };\n})();\n");
  CHECK(w.issues("D04").empty());
  test::write(w.d / "blocks/content/content.js", "/** @typedef {{id: string}} Texts */\nvar content = { all: [] };  // texts come later\n");
  const auto d = w.issues("D04");
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "content");
  CHECK_MESSAGE(core::contains(d[0].message, "texts() -> Texts"), d[0].message);
}

TEST_CASE("web: a block or a parameter named like a word of the language gives a skeleton that can be read (ADR 0086)") {
  CHECK(code::script_global("export") == "export_block");
  CHECK(code::script_global("default") == "default_block");
  Web w;
  w.card("export", "kind leaf\nthread any\nfn save(class, items) -> void\n");
  REQUIRE(code::write_skel(w.schema(), "export"));
  at(w.file("blocks/export/export.js"), "var export_block = {");
  at(w.file("blocks/export/export.js"), "save: function (class_, items) {");
  Web p("python");
  p.card("robot", "kind leaf\nthread any\nfn walk(from, to) -> void\n");
  REQUIRE(code::write_skel(p.schema(), "robot"));
  at(p.file("blocks/robot/robot.py"), "def walk(from_, to):");
}
