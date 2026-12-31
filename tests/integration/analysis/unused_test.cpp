#include <doctest/doctest.h>

#include <string>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/unused.hpp"
#include "kk/analysis/views.hpp"
#include "kk/test/support.hpp"

// A block of the library brings more functions than one project needs (docs/adr/0125).
using namespace kk;

namespace {

struct Shop {
  test::TempDir d{"unused"};
  Shop() {
    test::write(d / "project.ksl", "@project shop\nlang    python\n");
    test::write(d / "blocks/pager/block.ksl",
                "@block pager\npurpose pages of a list\nkind    leaf\nthread  any\norigin  shop:pager@1 lang=python\nfn      page(items, after) -> page\nfn      last(items) -> page\nfn      pages(items) -> int\n");
    test::write(d / "blocks/pager/pager.py", "def page(items, after):\n    return last(items)\n\ndef last(items):\n    return items\n\ndef pages(items):\n    return 1\n");
    test::write(d / "blocks/app/block.ksl", "@block app\npurpose shows them\nkind    entry\nthread  main\ncall    pager:page\n");
    test::write(d / "blocks/app/app.py", "import pager\n\ndef show(items):\n    return pager.page(items, None)\n");
    test::write(d / "blocks/app/tests/test_app.py", "import pager\n\ndef test_last():\n    assert pager.last([1])\n");
  }
  std::string said(const std::string& id) const {
    auto idx = analysis::Index::open(d.path());
    REQUIRE(idx);
    const auto analyzer = analysis::code_analyzer();
    REQUIRE((*idx)->update({.analyzer = analyzer.get()}));
    const auto* b = (*idx)->schema()->find(id);
    REQUIRE(b != nullptr);
    const auto said = analysis::unused_line(analysis::unused_functions(**idx, *b));
    const auto view = analysis::Views(**idx).view(id, 2);
    REQUIRE(view);
    CHECK_MESSAGE((view->find("not used here") != std::string::npos) == (!said.empty() && b->from_shop().has_value()), *view);
    if (!said.empty()) CHECK(view->find(b->from_shop() ? said + "\n" : "purpose") != std::string::npos);
    return said;
  }
};

}  // namespace

TEST_CASE("unused: what no code outside of a block calls, a test and the block itself do not count (ADR 0125)") {
  const Shop s;
  CHECK(s.said("pager") == "not used here: last(), pages()");
  // Handed on, it is used.
  test::write(s.d / "blocks/app/app.py", "import pager\n\ndef show(items):\n    each(items, pager.last)\n    return pager.page(items, None)\n");
  CHECK(s.said("pager") == "not used here: pages()");
  test::write(s.d / "blocks/app/app.py", "from pager import last\n\ndef show(items):\n    page = 1  # the page of today\n    each(items, last)\n    return page\n");
  CHECK(s.said("pager") == "not used here: page(), pages()");  // a name of its own is none of the block
  test::write(s.d / "blocks/app/app.py", "from pager import page, last, pages\n\ndef show(items):\n    return page(items, pages(last(items)))\n");
  CHECK(s.said("pager").empty());
}

TEST_CASE("unused: a name outside of every function counts wherever it stands, a page is read by its words (ADR 0125)") {
  const Shop s;
  test::write(s.d / "blocks/app/index.html", "<button onclick=\"pages()\">next</button>\n");
  CHECK(s.said("pager") == "not used here: last()");
  test::write(s.d / "blocks/app/app.py", "import pager\n\nTABLE = {'end': pager.last, 'cut': pager.page}\n");
  CHECK(s.said("pager").empty());
}

TEST_CASE("unused: empty lines shift no line of a function (T-0028)") {
  const Shop s;
  test::write(s.d / "blocks/app/app.py",
              "\n\n\n\n\n\n\n\ndef show(items):\n    a = 1\n    b = 2\n    c = 3\n    d = 4\n    e = 5\n    f = 6\n    return items\n\nfrom pager import (\n    page,\n)\nHOOKS = [page]\n");
  CHECK(s.said("pager") == "not used here: last(), pages()");
}

TEST_CASE("unused: an example and another block of that name do not speak for the project (ADR 0125)") {
  const Shop s;
  test::write(s.d / "blocks/app/example/main.py", "import pager\nprint(pager.pages([1]))\n");
  CHECK(s.said("pager") == "not used here: last(), pages()");
  CHECK(s.said("app").empty());  // it has no fn lines
}
