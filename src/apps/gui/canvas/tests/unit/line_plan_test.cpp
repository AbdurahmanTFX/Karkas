// What a block of the library is handed is a thin line of its own (docs/adr/0123).
#include "line_plan.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <string>

#include "kk/project/schema.hpp"
#include "lines.hpp"

using namespace kk;
using namespace kk::gui;

namespace {

// Three blocks beside each other, the first two in the group web.
struct Level {
  Model m;
  Units units;
  Places places;
  Bends bends{"no/such/bends.json"};
  GhostView ghost;
  LinePlan plan;

  explicit Level(const std::string& origin) {
    auto snap = std::make_shared<analysis::Snapshot>();
    auto schema = std::make_shared<project::Schema>();
    for (const std::string id : {"login", "rate_limiter", "sessions"}) {
      analysis::BlockRow row;
      row.id = id;
      row.kind = "leaf";
      snap->blocks.push_back(row);
      m.graph.nodes.push_back({id, 100, 50});
      const float x = 200.0f * static_cast<float>(places.size());
      places[id] = Box{ImVec2(x, 0), ImVec2(x + 100, 50)};
    }
    project::Block login;
    login.id = "login";
    login.origin = {origin, {}, 0, 0, true};
    schema->blocks.push_back(login);
    m.snap = snap;
    m.schema = schema;
    units.refresh(m, false, false);
    plan.refresh({m, units, places, bends, ghost, false, false, false});
  }
};

}  // namespace

TEST_CASE("lines: a block of the library has a line from each block it is handed") {
  const Level level("shop:login@1 lang=python takes=sessions,rate_limiter,gone");
  REQUIRE(level.plan.lines().size() == 2);
  for (const auto& line : level.plan.lines()) {
    CHECK(line.kind == "handed");
    CHECK(line.b == "login");
    REQUIRE(line.rows.size() == 1);
    CHECK(line.rows.front()->dst_block == "login");
  }
  CHECK(level.plan.lines()[0].a == "sessions");
  CHECK(level.plan.lines()[1].a == "rate_limiter");
  CHECK(level.plan.lines()[0].lid != level.plan.lines()[1].lid);
  CHECK(Level("shop:login@1").plan.lines().empty());
}

TEST_CASE("lines: what is handed is no link of a card, nothing of it can be removed") {
  const Level level("shop:login@1 takes=sessions");
  REQUIRE(level.plan.lines().size() == 1);
  CHECK_FALSE(Lines::removable(level.plan.lines().front()));
  Planned call{.kind = "call", .a = "login", .b = "sessions"};
  CHECK(Lines::removable(call));
}
