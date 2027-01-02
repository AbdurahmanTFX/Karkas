#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>

#include "kk/analysis/folders.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

// The way to a function in code nobody has cut (docs/adr/0124).
using namespace kk;

namespace {

// Facts of a file without an analyzer: a line "int f(" is the function f.
struct Lines : analysis::ICodeAnalyzer {
  analysis::FileFacts analyze(const analysis::CodeFile&, std::string_view text) override {
    analysis::FileFacts out;
    int n = 0;
    for (const auto& l : base::split(text, '\n', false)) {
      ++n;
      if (!l.starts_with("int ")) continue;
      const auto name = l.substr(4, l.find('(') - 4);
      out.symbols.push_back({name, "function", n});
      out.defs.push_back({.name = name, .kind = "function", .from = n, .to = n});
    }
    return out;
  }
  analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
};

struct Box {
  test::TempDir d{"box_views"};
  Lines lines;
  std::unique_ptr<analysis::Index> idx;
  Box() {
    test::write(d / "project.ksl", "@project old\nlang    cpp\n");
    test::write(d / "blocks/code/block.ksl", "@block code\npurpose the code as it was found\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
    test::write(d / "blocks/foreign/block.ksl", "@block foreign\npurpose theirs\nkind    group\n");
    test::write(d / "blocks/foreign/sdl/block.ksl", "@block foreign.sdl\npurpose theirs\nkind    leaf\nthread  any\nfiles   libs/sdl/\nbox     closed\n");
    test::write(d / "libs/sdl/hash_seed.c", "int hash_seed(int n) { return n; }\n");
    test::write(d / "main.c", "int main(void) { return 0; }\n");
    test::write(d / "lib/common/hash.c", "int hash_seed(int n) { return n; }\nint hash_end(int n) { return n; }\n");
    test::write(d / "lib/common/hash.h", "int hash_seed(int n);\n");
    test::write(d / "lib/common/pool.c", "int pool_make(void) { return 0; }\n");
    test::write(d / "lib/big/a.c", "int big_a(void) { return 0; }\n" + std::string(400, '\n'));
    idx = std::move(*analysis::Index::open(d.path()));
    REQUIRE(idx->update({false, &lines}));
  }
  analysis::Views views() { return analysis::Views(*idx); }
};

}  // namespace

TEST_CASE("views: a box shows its folders, a folder what is defined in it, a name one function (ADR 0124)") {
  Box b;
  const std::string folders =
      "./ itself       1 file        1 line\n"
      "lib/big/        1 file      401 lines\n"
      "lib/common/     3 files       4 lines\n";
  const auto all = b.views().code_of("code", "");
  REQUIRE(all);
  CHECK(*all == folders + "kk_code(code, <folder>) lists what is defined there, kk_code(code, <function>) gives one\n");
  const auto seen = b.views().view("code", 2);
  REQUIRE(seen);
  CHECK_MESSAGE(base::contains(*seen, "box     open\n"), *seen);
  CHECK_MESSAGE(base::contains(*seen, "--- folders\n" + folders), *seen);
  CHECK_MESSAGE(base::contains(b.views().overview(), "--- folders of code\n" + folders), b.views().overview());
  const auto theirs = b.views().view("foreign.sdl", 2);
  REQUIRE(theirs);
  CHECK_MESSAGE(base::contains(*theirs, "--- folders\nlibs/sdl/     1 file\n"), *theirs);  // nobody has counted their lines
  const auto common = b.views().code_of("code", "lib/common/");
  REQUIRE(common);
  CHECK(*common == "lib/common/hash.c (2 lines): hash_seed, hash_end\nlib/common/pool.c (1 lines): pool_make\nlib/common/hash.h (1 lines): hash_seed\n");
  const auto one = b.views().code_of("code", "hash_end");
  REQUIRE(one);
  CHECK(*one == "lib/common/hash.c:2-2\nint hash_end(int n) { return n; }\n");
  CHECK_FALSE(b.views().code_of("code", "nothing_like_it"));
}

TEST_CASE("views: a symptom leads to a file of the box and its functions, not to the libraries of others (ADR 0124)") {
  Box b;
  const auto said = b.views().locate("the hash seed is wrong");
  CHECK_MESSAGE(base::contains(said, "1. code  "), said);
  CHECK_MESSAGE(base::contains(said, "   files lib/common/hash.c lib/common/hash.h\n"), said);
  CHECK_MESSAGE(base::contains(said, "hash_seed (lib/common/hash.c:1)"), said);
  CHECK_FALSE_MESSAGE(base::contains(said, "sdl"), said);
  CHECK_FALSE_MESSAGE(base::contains(said, "pool"), said);
}

TEST_CASE("views: a hundred folders are at most 40 lines, the biggest ones are opened (ADR 0124)") {
  Box b;
  for (int i = 0; i < 60; ++i) test::write(b.d / ("lib/small/s" + std::to_string(i) + "/x.c"), "int x(void) { return 0; }\n");
  for (int i = 0; i < 20; ++i) test::write(b.d / ("lib/wide/w" + std::to_string(i) + "/x.c"), "int x(void) { return 0; }\n" + std::string(50, '\n'));
  REQUIRE(b.idx->update({false, &b.lines}));
  const auto rows = analysis::folders_of(*b.idx, "code");
  CHECK(rows.size() <= 40);
  std::size_t files = 0;
  for (const auto& r : rows) files += r.files;
  CHECK(files == 85);
  const auto has = [&](const std::string& path) { return std::ranges::contains(rows, path, &analysis::FolderRow::path); };
  CHECK(has("lib/small/"));
  CHECK(has("lib/wide/w7/"));
}
