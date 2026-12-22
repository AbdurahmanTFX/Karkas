#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/ksl.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;

namespace {

constexpr const char* kWords = R"(
  type data
  type frame is=data
  type header of=frame
  type table is=data
  type file is=data
  type order
  cond multithread
)";

std::string card(const std::string& id, const std::string& lines = {}, const std::string& kind = "leaf") {
  return "@block " + id + "\npurpose does " + id + "\nkind    " + kind + "\n" + (kind == "group" ? "" : "thread  any\n") + lines;
}

// app (entry) calls lib.read, which calls lib.fse; lib is a group.
std::map<std::string, std::string> files() {
  return {{"words.ksl", test::words_ksl(kWords)},
          {"app/block.ksl", card("app", "call    lib.read:read_frame\npart    app\nneed    app.A1 decodes(frame)\n", "entry")},
          {"app/impl/main.cpp", "#include \"read.hpp\"\nint main() { return read_frame(1); }\n"},
          {"lib/block.ksl", card("lib", "", "group")},
          {"lib/fse/block.ksl", card("lib.fse", "fn      build_table(n) -> int\n"
                                                "part    table fse.cpp\npart    inner inner.cpp\n"
                                                "give    table.G1 builds(table)\ngive    table.G2 keeps(order) kind=impl\ngive    inner.G1 verifies(table)\n")},
          {"lib/fse/api/fse.hpp", "#pragma once\nint build_table(int n);\n"},
          {"lib/fse/impl/fse.cpp", "#include \"fse.hpp\"\nint check_table(int n);\nint build_table(int n) { return check_table(n); }\n"},
          {"lib/fse/impl/inner.cpp", "int check_table(int n) { return n; }\n"},
          {"lib/read/block.ksl", card("lib.read", "fn      read_frame(n) -> int\ncall    lib.fse:build_table\n"
                                                  "part    frame read.cpp\npart    file file.cpp\n"
                                                  "give    frame.G1 decodes(frame) rely=\"A1 & A2\"\nneed    frame.A1 builds(table)\nneed    frame.A2 reads(file)\n"
                                                  "give    file.G1 reads(file)\nneed    file.A1 reads(data) by=outside\n")},
          {"lib/read/api/read.hpp", "#pragma once\nint read_frame(int n);\n"},
          {"lib/read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint open_file(int n);\nint read_frame(int n) { return build_table(open_file(n)); }\n"},
          {"lib/read/impl/file.cpp", "int open_file(int n) { return n; }\n"}};
}

struct Made {
  explicit Made(const std::map<std::string, std::string>& f) : project({f.begin(), f.end()}), schema(project.schema()), graph(analysis::build_units(schema, test::CodeProject::facts(schema))), a(assemble(schema, graph)) {}
  test::CodeProject project;
  project::Schema schema;
  analysis::UnitGraph graph;
  Assembly a;

  [[nodiscard]] std::string met(const std::string& ref) const {
    for (const auto& s : a.support) {
      if (a.parts[s.part].block + ":" + s.need->ref() != ref) continue;
      std::string out(to_string(s.met));
      for (const auto& [part, give] : s.by) out += " " + a.parts[part].block + ":" + give->ref();
      return out;
    }
    return "?";
  }
  [[nodiscard]] std::string gives(const std::string& scope) const {
    std::vector<std::string> out;
    for (const auto& g : formula_of(a, scope).gives) out.push_back(a.parts[g.part].block + ":" + g.give->ref());
    return base::join(out, " ");
  }
  [[nodiscard]] std::string needs(const std::string& scope) const {
    std::vector<std::string> out;
    for (const auto& n : formula_of(a, scope).needs) out.push_back(a.parts[n.part].block + ":" + n.need->ref() + " " + std::string(to_string(n.met)));
    return base::join(out, ", ");
  }
};

}  // namespace

TEST_CASE("assembly: the parts of a project, who uses whom") {
  const Made m(files());
  std::vector<std::string> ids;
  for (const auto& p : m.a.parts) ids.push_back(p.id());
  CHECK(base::join(ids, " ") == "app:app lib.fse:table lib.fse:inner lib.read:frame lib.read:file");
  const auto frame = *m.a.find("lib.read:frame");
  CHECK(m.a.parts[frame].uses == std::vector<std::size_t>{*m.a.find("lib.fse", "table"), *m.a.find("lib.read", "file")});
  CHECK(m.a.parts[frame].used_by == std::vector<std::size_t>{*m.a.find("app", "app")});
  CHECK(m.a.parts[frame].exported);
  CHECK_FALSE(m.a.parts[*m.a.find("lib.fse:inner")].exported);
  CHECK_FALSE(m.a.find("lib.fse:nothing").has_value());
}

TEST_CASE("assembly: a need is met by a part that is really used") {
  const Made m(files());
  CHECK(m.met("app:app.A1") == "given lib.read:frame.G1");
  CHECK(m.met("lib.read:frame.A1") == "given lib.fse:table.G1");
  CHECK(m.met("lib.read:frame.A2") == "given lib.read:file.G1");
  CHECK(m.met("lib.read:file.A1") == "outside");
  // The call is gone: a part that only could give it does not count.
  auto f = files();
  f["lib/read/impl/read.cpp"] = "#include \"read.hpp\"\nint open_file(int n);\nint read_frame(int n) { return open_file(n); }\n";
  CHECK(Made(f).met("lib.read:frame.A1") == "nobody");
  // A guarantee under a condition the need does not name is not enough, one of a part of the thing neither.
  f = files();
  f["lib/fse/block.ksl"] = base::replace_all(f["lib/fse/block.ksl"], "builds(table)", "builds(table) @multithread");
  CHECK(Made(f).met("lib.read:frame.A1") == "nobody");
  // How it works inside is no promise.
  f = files();
  f["lib/fse/block.ksl"] = base::replace_all(f["lib/fse/block.ksl"], "table.G1 builds(table)", "table.G1 builds(table) kind=impl");
  CHECK(Made(f).met("lib.read:frame.A1") == "nobody");
  // The supplier has no formula yet.
  f = files();
  f["lib/fse/block.ksl"] = card("lib.fse", "fn      build_table(n) -> int\n");
  CHECK(Made(f).met("lib.read:frame.A1") == "unknown");
}

TEST_CASE("assembly: by= names the supplier no call shows") {
  auto f = files();
  auto by = [&](const std::string& what) {
    auto g = f;
    g["lib/read/block.ksl"] = base::replace_all(g["lib/read/block.ksl"], "frame.A1 builds(table)", "frame.A1 builds(table) by=" + what);
    return Made(g).met("lib.read:frame.A1");
  };
  CHECK(by("lib.fse:table.G1") == "named lib.fse:table.G1");
  CHECK(by("lib.fse:inner.G1") == "broken lib.fse:inner.G1");  // it says something else
  CHECK(by("lib.fse:table.G7") == "broken");                   // it is gone
  CHECK(by("lib.fse") == "trusted");
  CHECK(by("outside") == "outside");
  CHECK(by("file.G1") == "broken lib.read:file.G1");
}

TEST_CASE("assembly: what a block and a group say to the outside") {
  const Made m(files());
  CHECK(m.gives("lib.fse") == "lib.fse:table.G1");  // not what is inside, not how it works
  CHECK(m.needs("lib.fse") == "");
  CHECK(m.gives("lib.read") == "lib.read:frame.G1");
  CHECK(m.needs("lib.read") == "lib.read:frame.A1 given, lib.read:file.A1 outside");
  CHECK(m.gives("lib") == "lib.read:frame.G1");
  CHECK(m.needs("lib") == "lib.read:file.A1 outside");  // the table comes from inside now
  CHECK(m.gives("app") == "");
  CHECK(m.needs("app") == "app:app.A1 given");
  CHECK(m.needs("") == "lib.read:file.A1 outside");
  const auto text = to_text(m.a, formula_of(m.a, "lib.read"));
  CHECK(base::contains(text, "decodes(frame)"));
  CHECK(base::contains(text, "builds(table)"));
  CHECK(base::contains(text, "lib.fse:table.G1"));
}

TEST_CASE("assembly: the hash of a formula changes with what it says, not with how the block is divided") {
  const auto before = formula_of(Made(files()).a, "lib.read").hash;
  auto f = files();
  f["lib/read/block.ksl"] = card("lib.read", "fn      read_frame(n) -> int\ncall    lib.fse:build_table\n"
                                             "part    all\ngive    all.G5 decodes(frame)\nneed    all.A7 reads(data) by=outside\nneed    all.A2 builds(table)\ngive    all.G9 verifies(file) kind=impl\n");
  CHECK(formula_of(Made(f).a, "lib.read").hash == before);
  f["lib/read/block.ksl"] = base::replace_all(f["lib/read/block.ksl"], "decodes(frame)", "decodes(frame) @multithread");
  CHECK(formula_of(Made(f).a, "lib.read").hash != before);
}

TEST_CASE("assembly: guarantees that rest on each other are named") {
  auto f = files();
  f["lib/fse/block.ksl"] = base::replace_all(f["lib/fse/block.ksl"], "give    table.G1 builds(table)\n", "give    table.G1 builds(table) rely=A1\nneed    table.A1 verifies(table)\n");
  f["lib/fse/block.ksl"] = base::replace_all(f["lib/fse/block.ksl"], "give    inner.G1 verifies(table)\n", "give    inner.G1 verifies(table)\nneed    inner.A1 builds(table) by=table.G1\n");
  const Made m(f);
  REQUIRE(m.a.circles.size() == 1);
  CHECK(base::join(m.a.circles[0], " ") == "lib.fse:inner.G1 lib.fse:table.G1");
  CHECK(Made(files()).a.circles.empty());
}

TEST_CASE("assembly: what falls when something is lost") {
  auto f = files();
  f["lib/read/block.ksl"] = base::replace_all(f["lib/read/block.ksl"], "give    file.G1 reads(file)\n", "give    file.G1 reads(file)\ngive    frame.G2 keeps(order) rely=\"A1 | A2\"\ngive    frame.G3 verifies(header) rely=G1\n");
  const Made m(f);
  auto lost = [&](std::set<std::string> what) { return base::join(m.a.lost([&](const std::string& ref) { return what.contains(ref); }), " "); };
  CHECK(lost({}) == "");
  CHECK(lost({"lib.fse:table.G1"}) == "lib.fse:table.G1 lib.read:frame.G1 lib.read:frame.G3");  // G2 has another support
  CHECK(lost({"lib.read:frame.A2"}) == "lib.read:frame.G1 lib.read:frame.G3");
  CHECK(lost({"lib.fse:table.G1", "lib.read:file.G1"}) == "lib.fse:table.G1 lib.read:file.G1 lib.read:frame.G1 lib.read:frame.G2 lib.read:frame.G3");
}

TEST_CASE("assembly: how far a part is") {
  auto f = files();
  f["lib/fse/block.ksl"] = card("lib.fse", "fn      build_table(n) -> int\n");
  f["lib/read/block.ksl"] = base::replace_all(f["lib/read/block.ksl"], "give    file.G1 reads(file)\n", "");
  f["lib/read/block.ksl"] = base::replace_all(f["lib/read/block.ksl"], "decodes(frame) rely", "decodes(frame) src=test rely");
  const Made m(f);
  auto state = [&](const char* id) { return state_of(m.a.parts[*m.a.find(id)]); };
  CHECK(state("lib.fse:fse") == "fog");
  CHECK(state("lib.read:frame") == "verified");
  CHECK(state("lib.read:file") == "stub");
  f = files();
  CHECK(state_of(Made(f).a.parts[1]) == "carded");
  f["lib/fse/block.ksl"] = base::replace_all(f["lib/fse/block.ksl"], "table.G1 builds(table)", "table.G1 builds(table) src=human");
  CHECK(state_of(Made(f).a.parts[1]) == "human");  // how it works inside does not count
}

TEST_CASE("assembly: without circles whatever is promised follows from what the outside gives, on 2,000 random projects") {
  std::mt19937 r(11);
  int with_circle = 0, wrong_without = 0, wrong_with = 0;
  for (int round = 0; round < 2000; ++round) {
    // One block of n parts, each with guarantees g<part>_<k> and needs met by the guarantees of others.
    const int n = 2 + static_cast<int>(r() % 5);
    project::Schema s;
    project::Dictionary d;
    std::string lines = "@words toy\n";
    for (int i = 0; i < n; ++i) lines += "type w" + std::to_string(i) + " \"w\"\n";
    s.words = project::Words(*project::parse_words(lines, "words.ksl"));
    std::string text = "@block b\npurpose does b\nkind leaf\nthread any\n";
    analysis::UnitGraph g;
    for (int i = 0; i < n; ++i) {
      analysis::Unit u;
      u.block = "b";
      u.name = "f" + std::to_string(i);
      u.kind = "function";
      u.at.push_back({"b.cpp", i * 10 + 1, i * 10 + 9, false});
      g.units.push_back(u);
      text += "part p" + std::to_string(i) + " f" + std::to_string(i) + "\ngive p" + std::to_string(i) + ".G1 keeps(w" + std::to_string(i) + ")\n";
    }
    const bool any_way = r() % 3 == 0;  // calls in both directions: circles may come up
    for (int i = 0; i < n; ++i) {
      int id = 0;
      for (int k = 0; k < n; ++k) {
        if (k == i || (!any_way && k < i) || r() % 100 >= 40) continue;
        g.edges.push_back({static_cast<std::size_t>(i), static_cast<std::size_t>(k), true});
        text += "need p" + std::to_string(i) + ".A" + std::to_string(++id) + " keeps(w" + std::to_string(k) + ")\n";
      }
    }
    auto b = project::parse_block_text(text, "b/block.ksl");
    REQUIRE(b);
    s.blocks.push_back(*b);
    const auto a = assemble(s, g);
    // From below: a guarantee is true once all it rests on is.
    std::set<std::string> truth;
    for (bool more = true; more;) {
      more = false;
      for (std::size_t p = 0; p < a.parts.size(); ++p) {
        if (truth.contains(a.parts[p].name)) continue;
        const bool all = std::ranges::all_of(a.support, [&](const Support& x) { return x.part != p || std::ranges::any_of(x.by, [&](const auto& y) { return truth.contains(a.parts[y.first].name); }); });
        if (all) more = truth.insert(a.parts[p].name).second;
      }
    }
    const bool follows = truth.size() == a.parts.size();
    if (!a.circles.empty()) {
      ++with_circle;
      wrong_with += follows ? 1 : 0;
    } else {
      wrong_without += follows ? 0 : 1;
    }
  }
  CHECK(wrong_without == 0);
  CHECK(wrong_with == 0);
  CHECK(with_circle > 100);
}
