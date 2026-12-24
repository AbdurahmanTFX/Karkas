// D12: keys read of data another block makes (docs/adr/0091).
#include <doctest/doctest.h>

#include "kk/analysis/drift.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Game {
  test::TempDir d{"d12"};
  explicit Game(const std::string& lang = "html css javascript") {
    test::write(d / "project.ksl", "@project game\nlang    " + lang + "\nidea    wash a pig\n");
    card("app", "kind entry\nthread main\ncall hud:mount\ncall data:texts\ncall data:tools\n");
    card("hud", "kind leaf\nthread main\nfn mount(root, texts, tools) -> Object\ninv shows them\n");
    card("data", "kind leaf\nthread main\nfn texts() -> Object\nfn tools() -> Array\ninv texts are Russian\nnote tools items: { id, label, icon_svg }\n");
    js("data", "var data = { texts: function () { return { title: 'Pig', mute_on: 'Sound' }; }, tools: function () { return [{ id: 'hose', label: 'Hose', icon_svg: '' }]; } };\n");
  }
  void card(const std::string& id, const std::string& lines) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines);
  }
  void js(const std::string& id, const std::string& code, const std::string& ext = ".js") { test::write(d / ("blocks/" + id + "/" + id + ext), code); }
  std::vector<std::string> found() {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    std::vector<std::string> out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D12") out.push_back(i.block + ":" + std::to_string(i.loc.line) + " " + i.message);
    }
    return out;
  }
};

}  // namespace

TEST_CASE("D12: a key the maker of the data does not give, read through an alias, an item or a destructuring") {
  Game g;
  g.js("hud", "var hud = { mount: function (root, texts, tools) {\n"
              "  var s = texts || {};\n"
              "  root.title = s.title;\n"
              "  root.mute = s.mute_label;  // s.not_this\n"
              "  tools.forEach(function (tool) { root.add(tool.id, tool.icon); });\n"
              "  var n = tools.length;\n"
              "} };\n");
  CHECK(g.found() == std::vector<std::string>{"hud:4 reads mute_label of texts, but data:texts gives no such key (by its card and its code)",
                                              "hud:5 reads icon of tools, but data:tools gives no such key (by its card and its code)"});
  g.js("hud", "var hud = { mount: function (root, texts, tools) {\n  var list = Array.isArray(tools) ? tools : [];\n  for (var i = 0; i < list.length; i += 1) {\n"
              "    var tool = list[i];\n    root.add(tool.label, tool.icon);\n  }\n} };\n");
  CHECK(g.found() == std::vector<std::string>{"hud:5 reads icon of tools, but data:tools gives no such key (by its card and its code)"});
  g.js("hud", "var hud = { mount: function (root, texts, tools) {\n  var { title, mute_label: label } = texts;\n  for (const t of tools) root.add(t['icon_svg'], t.glyph);\n} };\n");
  CHECK(g.found() == std::vector<std::string>{"hud:2 reads mute_label of texts, but data:texts gives no such key (by its card and its code)",
                                              "hud:3 reads glyph of tools, but data:tools gives no such key (by its card and its code)"});
}

TEST_CASE("D12: nothing is said when the names fit, the block between them gives others, or nobody knows them yet") {
  Game g;
  const std::string reads = "var hud = { mount: function (root, texts) { root.mute = texts.mute_label; texts.seen = 1; texts.keys(); } };\n";
  g.js("hud", "var hud = { mount: function (root, texts) { root.mute = texts.mute_on; } };\n");
  CHECK(g.found().empty());
  g.js("hud", reads);
  CHECK(g.found().size() == 1);
  g.js("app", "var t = data.texts();\nhud.mount(document.body, { mute_label: t.mute_on }, data.tools());\n");
  CHECK(g.found().empty());
  g.js("hud", "var hud = { mount: function (root, texts, tools) { var tool = tools[0] || {}; root.mute = tool.name || tool.label || tool.title_text; } };\n");
  CHECK(g.found().empty());  // one of the names it tries fits
  g.js("hud", reads);
  std::filesystem::remove(g.d / "blocks/app/app.js");
  std::filesystem::remove(g.d / "blocks/data/data.js");  // not written, and its card says nothing of texts
  CHECK(g.found().empty());
}

TEST_CASE("D02: a test may load the block whose data its own gets, the code may not") {
  Game g;
  auto d02 = [&] {
    auto s = project::load_schema(g.d.path());
    REQUIRE(s);
    std::vector<std::string> out;
    for (const auto& i : analysis::check_drift(*s)) {
      if (i.code == "D02") out.push_back(i.loc.file);
    }
    return out;
  };
  g.js("hud", "var hud = { mount: function (root, texts) { root.title = texts.title; } };\n");
  test::write(g.d / "blocks/hud/tests/unit/hud.test.js", "const data = require('../../../data/data.js');\n");
  CHECK(d02().empty());
  g.js("hud", "const data = require('../data/data.js');\nvar hud = { mount: function (root, texts) { root.title = texts.title; } };\n");
  CHECK(d02() == std::vector<std::string>{"blocks/hud/hud.js"});
  test::write(g.d / "blocks/data/tests/unit/data.test.js", "const hud = require('../../../hud/hud.js');\n");
  CHECK(d02().size() == 2);  // hud makes nothing for data
}

TEST_CASE("D12: what a block fetches itself, in JavaScript and Python") {
  Game g;
  g.js("app", "(async function () {\n  var t = data.texts();\n  document.title = t.heading;\n  const list = await data.tools();\n  show(list[0].id);\n})();\n");
  CHECK(g.found() == std::vector<std::string>{"app:3 reads heading of t, but data:texts gives no such key (by its card and its code)"});

  Game py("python");
  std::filesystem::remove(py.d / "blocks/data/data.js");
  py.js("data", "def texts():\n    return {\"title\": \"Pig\"}\n\ndef tools():\n    return []\n", ".py");
  py.js("hud", "def mount(root, texts, tools):\n    root.title = texts[\"title\"]\n    root.mute = texts.get(\"mute\")\n", ".py");
  CHECK(py.found() == std::vector<std::string>{"hud:3 reads mute of texts, but data:texts gives no such key (by its card and its code)"});
  Game typed("typescript");
  typed.js("hud", "export function mount(root, texts, tools) { root.mute = texts.mute_label; }\n", ".ts");
  CHECK(typed.found().empty());
}
