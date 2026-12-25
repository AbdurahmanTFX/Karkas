#include <doctest/doctest.h>

#include <string>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/search.hpp"
#include "kk/guarantees/subjects.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;

TEST_CASE("subjects: the parts of a project with their suppliers, found by a task") {
  auto card = [](const std::string& id, const std::string& lines) { return "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  any\n" + lines; };
  test::CodeProject p({{"words.ksl", test::words_ksl("type table\ntype frame\ntype order\narea codec\n")},
                       {"fse/block.ksl", card("fse", "fn      build_table(n) -> int\narea    defines=codec\npart    table\ngive    table.G1 builds(table)\ngive    table.G2 keeps(order) kind=impl\n")},
                       {"fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
                       {"fse/impl/fse.cpp", "#include \"fse.hpp\"\nint build_table(int n) { return n; }\n"},
                       {"other/block.ksl", card("other", "part    all\ngive    all.G1 builds(table)\n")},
                       {"other/impl/other.cpp", "int build_too(int n) { return n; }\n"},
                       {"read/block.ksl", card("read", "call    fse:build_table\npart    frame\ngive    frame.G1 decodes(frame)\nneed    frame.A1 builds(table)\nneed    frame.A2 reads(order) by=outside\n")},
                       {"read/impl/read.cpp", "#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n); }\n"},
                       {"fog/block.ksl", card("fog", "")},
                       {"fog/impl/fog.cpp", "int lost(int n) { return n; }\n"}});
  const auto schema = p.schema();
  const auto g = analysis::build_units(schema, test::CodeProject::facts(schema));
  const auto a = assemble(schema, g);
  const auto s = subjects_of(a);
  REQUIRE(s.size() == 4);
  CHECK(s[0].id == "fog:fog");
  CHECK(s[0].state == "fog");
  CHECK(s[1].id == "fse:table");
  CHECK(base::join(s[1].defines, " ") == "codec");
  CHECK(s[1].gives[1].inner);
  CHECK(s[3].id == "read:frame");
  CHECK(s[3].title == "does read");
  CHECK(s[3].state == "carded");
  REQUIRE(s[3].needs.size() == 2);
  CHECK(s[3].needs[0].id == "A1");
  CHECK(base::join(s[3].needs[0].met_by, " ") == "fse:table");  // not other:all, which only could
  CHECK(base::join(s[3].needs[1].met_by, " ") == "outside");
  const auto r = search(schema.words, s, *parse_task("change: decodes(frame)"));
  REQUIRE(r.rows.size() == 1);
  CHECK(r.rows[0].subject == 3);
}
