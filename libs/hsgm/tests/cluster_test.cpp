#include <doctest/doctest.h>

#include <string>

#include "kk/core/text.hpp"
#include "kk/hsgm/cluster.hpp"
#include "support.hpp"

using namespace kk::hsgm;
using kk::hsgm::test::Make;

TEST_CASE("cluster: the children of a group split by how they use each other, as an edit script (ADR 0060)") {
  Make m;
  m.block("g", "group");
  for (const auto* id : {"g.mesh", "g.shader", "g.texture", "g.mixer", "g.voice", "g.reverb", "g.log"}) m.block(id, "leaf");
  m.link("call", "g.mesh", "g.shader", "", "f").link("call", "g.shader", "g.texture", "", "f").link("call", "g.texture", "g.mesh", "", "f");
  m.link("call", "g.mixer", "g.voice", "", "f").link("call", "g.voice", "g.reverb", "", "f").link("call", "g.reverb", "g.mixer", "", "f");
  m.link("call", "g.mesh", "g.mixer", "", "f");
  auto p = propose_clusters(m.in, "g");
  CHECK(p.children == 7);
  REQUIRE(p.groups.size() == 2);
  CHECK(p.alone == std::vector<std::string>{"g.log"});
  auto script = edit_script(p);
  INFO(script);
  CHECK(kk::core::contains(script, "add-group g."));
  CHECK(kk::core::contains(script, "move g.shader g."));
  CHECK(kk::core::contains(script, "2 groups (1 stay)"));
}

TEST_CASE("cluster: children that do not fall apart give nothing to apply") {
  Make m;
  m.block("g", "group").block("g.a", "leaf").block("g.b", "leaf");
  m.link("call", "g.a", "g.b", "", "f");
  auto p = propose_clusters(m.in, "g");
  CHECK(p.groups.empty());
  CHECK(kk::core::contains(edit_script(p), "nothing to cut"));
}
