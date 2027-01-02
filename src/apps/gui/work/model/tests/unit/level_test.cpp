// The picture of a level with a change shown over it (docs/adr/0021).
#include "level.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "kk/analysis/index.hpp"
#include "kk/gui/worker.hpp"
#include "kk/layout/layout.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Level {
  test::FixtureCopy project{"wavkit"};
  gui::Model m;

  Level() {
    auto index = analysis::Index::open(project.path());
    REQUIRE(index);
    REQUIRE((*index)->update());
    m.snap = std::make_shared<const analysis::Snapshot>((*index)->snapshot());
    m.req.change = m.ghost.id = "C-0009";
  }
  void lay_out() {
    layout::SugiyamaEngine engine;
    gui::lay_out(m, layout::LayoutStore(project.path()), engine);
  }
  [[nodiscard]] const layout::Box* box(const std::string& id) const {
    const auto it = std::ranges::find(m.nested, id, &layout::Box::id);
    return it == m.nested.end() ? nullptr : &*it;
  }
  [[nodiscard]] bool real(const std::string& id) const { return std::ranges::contains(m.graph.nodes, id, &layout::Node::id) || m.level.pos.contains(id); }
};

bool inside(const layout::Box& b, const layout::Box& frame) {
  return b.x >= frame.x && b.y >= frame.y && b.x + b.w <= frame.x + frame.w && b.y + b.h <= frame.y + frame.h;
}
bool apart(const layout::Box& a, const layout::Box& b) { return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y; }

}  // namespace

TEST_CASE("level: a block a change proposes has its place inside its group, where the group is opened in place (T-0023)") {
  Level l;
  l.m.ghost.blocks = {{.id = "dsp.reverb", .kind = "leaf", .purpose = "echoes", .ports = {{.block = "dsp.reverb", .name = "process", .dir = "fn"}}}};
  l.m.ghost.links = {{.kind = "call", .src_block = "dsp.chain", .src_port = "", .dst_block = "dsp.reverb", .dst_port = "process"}};
  SUBCASE("only this group") { l.m.req.expanded = {"dsp"}; }
  SUBCASE("all levels") { l.m.req.all_levels = true; }
  l.lay_out();
  const auto* added = l.box("dsp.reverb");
  REQUIRE(added != nullptr);
  CHECK(inside(*added, *l.box("dsp")));
  CHECK(added->h > 80);  // as high as its ports need
  for (const auto& b : l.m.nested) {
    if (!b.group && b.id != added->id) CHECK_MESSAGE(apart(b, *added), b.id);
  }
  CHECK_FALSE(l.real("dsp.reverb"));  // none of the project yet
  CHECK(l.real("dsp.chain"));

  // Another place for the blocks: they are to be put there.
  const auto with = l.m.layout_key;
  l.m.req.over = false;  // not drawn over the schema: no gap is left for it
  l.lay_out();
  CHECK(l.box("dsp.reverb") == nullptr);
  CHECK(l.m.layout_key != with);
}

TEST_CASE("level: a new group comes with its blocks, a closed one hides what comes into it (T-0023)") {
  Level l;
  l.m.ghost.blocks = {{.id = "dsp.reverb", .kind = "leaf", .purpose = "", .ports = {}},
                      {.id = "play", .kind = "group", .purpose = "", .ports = {}},
                      {.id = "play.list", .kind = "leaf", .purpose = "", .ports = {}}};
  SUBCASE("all levels") {
    l.m.req.all_levels = true;
    l.lay_out();
    REQUIRE(l.box("play") != nullptr);
    CHECK(l.box("play")->group);
    REQUIRE(l.box("play.list") != nullptr);
    CHECK(inside(*l.box("play.list"), *l.box("play")));
  }
  SUBCASE("another group opened") {
    l.m.req.expanded = {"stream"};
    l.lay_out();
    CHECK(l.box("dsp.reverb") == nullptr);
    REQUIRE(l.box("play") != nullptr);
    CHECK_FALSE(l.box("play")->group);
    CHECK(l.box("play.list") == nullptr);
  }
  SUBCASE("on its own level") {
    l.m.req.scope = "dsp";
    l.m.req.expanded = {"dsp.chain"};  // no group: nothing to open
    l.lay_out();
    CHECK(l.box("dsp.reverb") != nullptr);
    CHECK(l.box("play") == nullptr);
  }
}
