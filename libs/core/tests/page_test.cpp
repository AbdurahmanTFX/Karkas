#include <doctest/doctest.h>

#include "kk/core/page.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("page: the files the tags of a page load") {
  const auto refs = core::page_refs(R"(<!doctype html>
<html><head>
<!-- <script src="old.js"></script> -->
<link rel="stylesheet" href="../theme/theme.css">
<LINK rel=icon href=pig.ico>
<style>a { background: url(x.png) }</style>
</head><body>
<a href="other.html">x</a>
<img alt="a > b" src='img/pig.png'
     width=1>
<script>document.write('<script src="no.js"><\/script>')</script>
<script defer src="../gallery/gallery.js"></script>
<script type="module" src="app.js?v=2"></script>
</body></html>)");
  REQUIRE(refs.size() == 5);
  CHECK(refs[0].tag == "link");
  CHECK(refs[0].target == "../theme/theme.css");
  CHECK(refs[0].line == 4);
  CHECK(refs[1].target == "pig.ico");
  CHECK(refs[2].tag == "img");
  CHECK(refs[2].target == "img/pig.png");
  CHECK(refs[2].line == 9);
  CHECK(refs[3].target == "../gallery/gallery.js");
  CHECK_FALSE(refs[3].module);
  CHECK(refs[4].module);
}

TEST_CASE("page: a reference names a file next to the page or nothing") {
  CHECK(core::page_ref_file("blocks/app/index.html", "../theme/theme.css") == "blocks/theme/theme.css");
  CHECK(core::page_ref_file("blocks/app/index.html", "app.js?v=2#x") == "blocks/app/app.js");
  CHECK(core::page_ref_file("blocks/app/index.html", "./img/a%20pig.png") == "blocks/app/img/a pig.png");
  CHECK(core::page_ref_file("index.html", "a.js") == "a.js");
  for (const char* t : {"", "#top", "https://x.org/a.js", "//cdn.org/a.js", "data:image/png;base64,AA", "/src/main.ts", "{{ url }}/a.js",
                        "${base}/a.js", "%PUBLIC_URL%/a.js", "<%= x %>", "../../../a.js", "about:blank", "blob:x"}) {
    CHECK_MESSAGE(core::page_ref_file("blocks/app/index.html", t).empty(), t);
  }
}

TEST_CASE("page: an unfinished page ends the reading, it does not hang or crash") {
  for (const char* t : {"<", "<script", "<script src=", "<script src=\"a.js", "<!-- ", "<img src='a", "<script src=a.js>x", "</", "< script src=a>"}) {
    CHECK_MESSAGE(core::page_refs(t).size() <= 1, t);
  }
}

TEST_CASE("page: the files in the folder of a block outside C/C++ (ADR 0086)") {
  test::TempDir d{"flat_files"};
  test::write(d / "project.ksl", "@project site\nlang html css javascript\n");
  test::write(d / "blocks/ui/block.ksl", "@block ui\npurpose the page\nkind group\n");
  test::write(d / "blocks/ui/menu/block.ksl", "@block ui.menu\npurpose the menu\nkind leaf\nthread ui\nfn show() -> void\n");
  for (const char* f : {"menu.js", "img/pig.svg", "AGENTS.md", "CLAUDE.md", "pins.ksl", ".cache", "tests/unit/menu.test.js", "mocks/menu.js", "node_modules/x/x.js"}) {
    test::write(d / (std::string("blocks/ui/menu/") + f), "x\n");
  }
  auto s = core::load_schema(d.path());
  REQUIRE(s);
  auto names = [&](const char* id, bool tests) {
    std::vector<std::string> out;
    for (const auto& f : core::flat_block_files(*s, *s->find(id), tests)) out.push_back(core::rel_str(d / "blocks/ui/menu", f));
    return out;
  };
  CHECK(names("ui.menu", false) == std::vector<std::string>{"img/pig.svg", "menu.js"});
  CHECK(names("ui.menu", true) == std::vector<std::string>{"img/pig.svg", "menu.js", "tests/unit/menu.test.js"});
  CHECK(names("ui", true).empty());  // the files of a child are the child's
}
