// Two states of a project compared (ADR 0054): `karkas check --base`.
#include <doctest/doctest.h>

#include <algorithm>

#include "kk/base/text.hpp"
#include "kk/project/compare.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

using namespace kk;

namespace {

project::Schema schema_of(std::vector<std::string> cards) {
  project::Schema s;
  for (const auto& text : cards) {
    auto b = project::parse_block_text(text, "block.ksl");
    REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
    s.blocks.push_back(*b);
  }
  std::sort(s.blocks.begin(), s.blocks.end(), [](const project::Block& a, const project::Block& b) { return a.id < b.id; });
  return s;
}

project::Issue issue(std::string code, char sev, std::string block, std::string msg, std::string file, int line) {
  project::Issue i;
  i.code = std::move(code);
  i.severity = sev;
  i.block = std::move(block);
  i.message = std::move(msg);
  i.loc.file = std::move(file);
  i.loc.line = line;
  return i;
}

const char* kMix = "@block mix\npurpose mix tracks\nkind    leaf\nthread  main\nfn      set_gain(float) -> void\nuse     shared.types\n";

}  // namespace

TEST_CASE("compare: an issue whose line moved is the same issue, a second one of the same kind is new") {
  auto d02 = issue("D02", 'E', "mix", "includes io.reader api without link", "blocks/mix/impl/mix.cpp", 12);
  auto d08 = issue("D08", 'W', "eq", "leaf has no contract tests (tests/contract/)", "blocks/eq", 0);
  auto moved = d02;
  moved.loc.line = 40;
  auto again = d02;
  again.loc.line = 41;
  auto d = project::compare_issues({d02, d08}, {moved, again});
  REQUIRE(d.kept.size() == 1);
  CHECK(d.kept[0].loc.line == 40);  // the head's copy
  REQUIRE(d.added.size() == 1);
  CHECK(d.added[0].loc.line == 41);
  REQUIRE(d.fixed.size() == 1);
  CHECK(d.fixed[0].code == "D08");
}

TEST_CASE("compare: the schema delta names new and removed blocks, the card lines and the links") {
  auto base = schema_of({kMix, "@block old\npurpose gone soon\nkind    leaf\n",
                         "@block shared.types\npurpose types\nkind    shared\n"});
  auto head = schema_of({"@block mix\npurpose mix tracks\nkind    leaf\nthread  main\nfn      set_gain(float) -> void\n"
                         "fn      set_limit(float) -> void\nuse     shared.types\ncall    limiter:apply\n"
                         "hist    T-0001 the history changes with every ticket\n",
                         "@block limiter\npurpose clip-safe limiter\nkind    leaf\nfn      apply(Frame[]) -> void\n",
                         "@block shared.types\npurpose types\nkind    shared\n"});
  auto d = project::compare_schemas(base, head);
  REQUIRE(d.added.size() == 1);
  CHECK(d.added[0].id == "limiter");
  CHECK(d.added[0].kind == "leaf");
  CHECK(d.added[0].purpose == "clip-safe limiter");
  REQUIRE(d.removed.size() == 1);
  CHECK(d.removed[0].id == "old");
  REQUIRE(d.changed.size() == 1);
  CHECK(d.changed[0].block == "mix");
  CHECK(d.changed[0].removed.empty());
  CHECK(d.changed[0].added == std::vector<std::string>{"fn      set_limit(float) -> void", "call    limiter:apply"});
  CHECK(d.links_added == std::vector<std::string>{"call mix -> limiter:apply"});
  CHECK(d.links_removed.empty());
  CHECK(project::compare_schemas(head, head).empty());
}

TEST_CASE("compare: the pull request comment") {
  project::CheckReport r;
  r.blocks = 3;
  auto d02 = issue("D02", 'E', "mix", "includes io.reader api without link", "blocks/mix/impl/mix.cpp", 12);
  auto d04 = issue("D04", 'W', "mix", "fn get returns Result<int> in the card but int in the code", "blocks/mix/block.ksl", 5);
  auto w03 = issue("W03", 'W', "dsp", "group has 10 children", "blocks/dsp/block.ksl", 1);
  r.issues = {d04, d02, w03};
  r.has_base = true;
  r.base = "main";
  r.base_commit = "0123456789abcdef";
  r.base_warnings = 2;
  auto fixed = issue("D08", 'W', "eq", "leaf has no contract tests", "blocks/eq", 0);
  r.delta = project::compare_issues({w03, fixed}, r.issues);
  r.schema = project::compare_schemas(schema_of({kMix}), schema_of({kMix, "@block limiter\npurpose a *clip* limiter\nkind    leaf\n"}));
  auto md = project::check_markdown(r);
  MESSAGE(md);
  CHECK(md.starts_with("<!-- karkas-check -->\n### Karkas check: 1 new error, 1 new warning, 1 fixed\n"));
  CHECK(base::contains(md, "Compared with `main` (`0123456789`): 3 blocks; now 1 error and 2 warnings, before 0 errors and 2 warnings."));
  // Errors first; a message is plain text, not HTML or emphasis.
  CHECK(base::contains(md, "#### New in this change\n- **E D02** `mix` includes io.reader api without link · `blocks/mix/impl/mix.cpp:12`\n"
                     "- **W D04** `mix` fn get returns Result&lt;int&gt; in the card"));
  CHECK(base::contains(md, "#### Fixed\n- **W D08** `eq` leaf has no contract tests · `blocks/eq`\n"));
  CHECK(base::contains(md, "- added `limiter` (leaf): a \\*clip\\* limiter\n"));
  CHECK(base::contains(md, "<details><summary>Still there: 0 errors, 1 warning</summary>"));

  // A base given as a commit is named once.
  auto by_sha = r;
  by_sha.base = "0123456789abcdef";
  CHECK(base::contains(project::check_markdown(by_sha), "Compared with `0123456789`: 3 blocks;"));

  auto text = project::check_delta_text(r);
  CHECK(text.starts_with("check against main (0123456789): 1 new error, 1 new warning, 1 fixed\nnew:\n"
                         "  blocks/mix/impl/mix.cpp:12: E D02 mix: includes io.reader api without link\n"));
  CHECK(base::contains(text, "schema: +1 block\n  + block limiter (leaf): a *clip* limiter\n"));

  // Without a base: the issues of the tree, errors listed, warnings folded.
  project::CheckReport plain;
  plain.blocks = 3;
  plain.issues = {d04, d02};
  auto pmd = project::check_markdown(plain);
  CHECK(base::contains(pmd, "### Karkas check: 1 error, 1 warning\n\n3 blocks.\n\n#### Errors\n- **E D02**"));
  CHECK(base::contains(pmd, "<details><summary>1 warning</summary>"));
  project::CheckReport clean;
  CHECK(base::contains(project::check_markdown(clean), "### Karkas check: no issues\n"));
}

TEST_CASE("compare: a formula written into a card is no change of the card (ADR 0095)") {
  const auto base = schema_of({kMix});
  const auto head = schema_of({std::string(kMix) + "part    all code=91ab03cefe12aa01\ngive    all.G1 keeps(order)\n"});
  const auto d = project::compare_schemas(base, head);
  CHECK(d.changed.empty());
  CHECK(d.empty());
}
