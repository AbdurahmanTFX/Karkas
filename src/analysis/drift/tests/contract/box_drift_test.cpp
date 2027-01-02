#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

// Nothing is checked inside a box, everything at the border of what was cut out of it (docs/adr/0124).
using namespace kk;

namespace {

// old/: a.c calls hash() of hash.c and window() of a library nobody cuts; hash.c is cut out and calls log_it() of the box.
struct Old {
  test::TempDir d{"box_drift"};
  Old() {
    test::write(d / "project.ksl", "@project old\nlang    cpp\n");
    test::write(d / "src/a.c", "#include \"hash.h\"\n#include \"log.h\"\n#include \"../libs/win/win.h\"\n#include \"part.c\"\nint main(void) { window(); return (int)hash(\"x\"); }\n");
    test::write(d / "src/part.c", "static int part(void) { return 1; }\n");
    test::write(d / "src/log.h", "void log_it(const char* text);\nint never_written(void);\n");
    test::write(d / "src/log.c", "#include \"log.h\"\nvoid log_it(const char* text) { (void)text; }\n");
    test::write(d / "src/hash.h", "unsigned hash(const char* text);\n");
    test::write(d / "src/hash.c", "#include \"hash.h\"\n#include \"log.h\"\nunsigned hash(const char* text) { log_it(text); return 1; }\n");
    test::write(d / "libs/win/win.h", "void window(void);\n");
    test::write(d / "libs/win/win.c", "#include \"win.h\"\nvoid window(void) {}\n");
    card("code", "files ./\nbox open\n");
    card("win", "files libs/win/\nbox closed\n");
  }
  void card(const std::string& id, const std::string& lines) const { test::write(d / "blocks" / id / "block.ksl", "@block " + id + "\npurpose does " + id + "\nkind leaf\nthread any\n" + lines); }
  void cut(const std::string& links) const { card("hash", "files src/hash.h src/hash.c\nfn hash(text) -> unsigned\n" + links); }
  [[nodiscard]] project::Schema schema() const {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    return *s;
  }
  [[nodiscard]] std::string said() const {
    const auto s = schema();
    std::string out;
    for (const auto& i : project::check_schema(s)) out += i.str() + "\n";
    for (const auto& i : analysis::check_drift(s)) out += i.str() + "\n";
    return out;
  }
};

}  // namespace

TEST_CASE("drift: nothing is checked inside a box, nor of what it does with others (ADR 0124)") {
  Old o;
  CHECK(o.said() == "");
  o.cut("call code:log_it\n");
  CHECK(o.said() == "");  // the box calls hash() without a word on its card, and the two call each other
  test::write(o.d / "src/late.c", "int late(void) { return 1; }\n");
  test::write(o.d / "web/index.html", "<script src=\"gone.js\"></script>\n");
  CHECK(o.said() == "");
}

TEST_CASE("drift D02: what was cut out of a box says what it takes from it (ADR 0124)") {
  Old o;
  o.cut("");
  CHECK_MESSAGE(o.said().find("E D02 hash: includes code api without link") != std::string::npos, o.said());
  o.cut("use code\n");
  CHECK(o.said() == "");
}

TEST_CASE("drift D06: beside an open box of one folder no file is an orphan (ADR 0124)") {
  Old o;
  o.card("code", "files src/\nbox open\n");
  test::write(o.d / "tools/x.c", "int x;\n");
  CHECK(o.said() == "");
}

TEST_CASE("code files: those of a closed box are known by size and time, nobody reads them (ADR 0124)") {
  Old o;
  const auto files = [&] { return analysis::collect_code_files(o.schema()); };
  const auto at = [](const std::vector<analysis::CodeFile>& all, const std::string& path) {
    const auto it = std::ranges::find(all, path, &analysis::CodeFile::path);
    REQUIRE(it != all.end());
    return *it;
  };
  const auto before = files();
  CHECK(at(before, "libs/win/win.h").foreign);
  CHECK(at(before, "libs/win/win.h").role == "api");
  CHECK(at(before, "libs/win/win.h").block == "win");
  CHECK_FALSE(at(before, "src/a.c").foreign);
  CHECK(at(before, "src/a.c").lines == 5);
  test::write(o.d / "libs/win/win.h", "void window(void);\nvoid more(void);\n");
  CHECK(at(files(), "libs/win/win.h").hash != at(before, "libs/win/win.h").hash);
  CHECK(at(files(), "libs/win/win.c").hash == at(before, "libs/win/win.c").hash);
}
