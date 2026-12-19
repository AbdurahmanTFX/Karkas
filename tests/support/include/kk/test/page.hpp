#pragma once
// A page of five blocks: HTML, CSS and JavaScript.
#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <vector>

#include "kk/code/drift.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

namespace kk::test {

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

}  // namespace kk::test
