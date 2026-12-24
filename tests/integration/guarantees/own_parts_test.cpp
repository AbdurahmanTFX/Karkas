// The division into parts on real code: blocks of Karkas itself (docs/adr/0095).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("own parts: blocks of Karkas fall into parts that hold every function once") {
  auto schema = project::load_schema(test::source_dir());
  REQUIRE(schema);
  const std::vector<std::string> ids = {"agents.engine.ticket", "analysis.layout", "project.schema"};
  std::erase_if(schema->blocks, [&](const project::Block& b) { return b.has_code() && std::ranges::find(ids, b.id) == ids.end(); });
  const auto g = analysis::build_units(*schema, test::CodeProject::facts(*schema));
  for (const auto& id : ids) {
    CAPTURE(id);
    const auto [first, last] = g.of(id);
    REQUIRE(last > first + 20);
    const auto d = guarantees::divide(g, id);
    CHECK(d.parts.size() > 2);
    auto b = *schema->find(id);
    b.parts = d.parts;
    const auto p = guarantees::parts_of(g, b);
    CHECK(base::join(p.missing, " ") == "");
    std::vector<std::size_t> all;
    std::set<std::string> names;
    for (const auto& x : p.parts) {
      CAPTURE(x.name);
      CHECK_FALSE(x.units.empty());
      CHECK(names.insert(x.name).second);
      CHECK((x.lines <= 400 || std::ranges::any_of(d.notes, [&](const auto& n) { return n.starts_with(x.name + ":"); })));
      all.insert(all.end(), x.units.begin(), x.units.end());
    }
    std::ranges::sort(all);
    CHECK(all.size() == last - first);
    CHECK(std::ranges::adjacent_find(all) == all.end());
    for (const auto& c : guarantees::cut_circles(g, p)) {
      std::string units;
      for (const auto u : c) units += g.units[u].name + " in " + p.parts[static_cast<std::size_t>(p.part_of(u))].name + ", ";
      FAIL_CHECK("a circle is cut: " << units);
    }
    // What was divided once stays as it is.
    const auto again = guarantees::keep(g, b, true);
    REQUIRE(again.parts.size() == d.parts.size());
    for (std::size_t i = 0; i < d.parts.size(); ++i) {
      CHECK(again.parts[i].name == d.parts[i].name);
      CHECK(base::join(again.parts[i].units, " ") == base::join(d.parts[i].units, " "));
    }
  }
}
