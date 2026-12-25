#pragma once
// A library of three blocks and its dictionary, for the tests of the agents that write formulas and search by them.
#include <doctest/doctest.h>

#include <string>

#include "kk/agents/marking_options.hpp"
#include "kk/test/project_setup.hpp"
#include "kk/test/toy_words.hpp"

namespace kk::test {

// app calls read, read calls fse.
struct Lib : Setup {
  Lib() {
    write(d / "project.ksl", "@project lib\nlang cpp\nidea reads frames of a file\n");
    write(d / "words.ksl", words_ksl("type table\ntype frame\ntype order\ntype colour\n"));
    card("app", "kind entry\nthread any\ncall read:read_frame\n");
    card("read", "kind leaf\nthread any\nfn read_frame(n) -> int\ncall fse:build_table\n");
    card("fse", "kind leaf\nthread any\nfn build_table(n) -> int\ninv the table is whole\n");
    write(d / "blocks/app/impl/main.cpp", "#include \"read.hpp\"\nint main() { return read_frame(1); }\n");
    write(d / "blocks/read/api/read.hpp", "#pragma once\nint read_frame(int n);\n");
    write(d / "blocks/read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint read_frame(int n) {\n  int secret_of_read = build_table(n);\n  return secret_of_read;\n}\n");
    write(d / "blocks/fse/api/fse.hpp", "#pragma once\n// Builds the table a symbol is read with.\nint build_table(int n);\n");
    write(d / "blocks/fse/impl/fse.cpp", "#include \"fse.hpp\"\nint sort_table(int n) { return n * 2; }\nint build_table(int n) {\n  int body_of_build = sort_table(n);\n  return body_of_build;\n}\n");
  }
  void formula(const json& j) { model.tool("formula", j); }
  void table() { formula({{"gives", {{{"claim", "builds(table)"}, {"evidence", {"build_table"}}}}}}); }
  void frame() {
    formula({{"gives", {{{"claim", "decodes(frame)"}, {"evidence", {"read_frame"}}, {"rely", "builds(table)"}}}}, {"needs", {{{"claim", "builds(table)"}}}}});
  }
  void main_part() { formula({{"needs", {{{"claim", "decodes(frame)"}}}}}); }
  [[nodiscard]] std::string card_of(const std::string& block) const { return read(d / ("blocks/" + block + "/block.ksl")); }
  std::string marked(const agents::MarkingOptions& o = {}) {
    auto r = start().mark(o);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return *r;
  }
  void all() {
    table();
    frame();
    main_part();
    (void)marked();
    model.calls.clear();
  }
};

}  // namespace kk::test
