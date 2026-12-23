#include <doctest/doctest.h>

#include <string>

#include "kk/project/claim.hpp"
#include "kk/project/model.hpp"

using namespace kk;

namespace {

project::Claim claim(std::string_view text) {
  auto c = project::parse_claim(text);
  if (!c) FAIL(c.error().str());
  return *c;
}

project::Block card(const std::string& lines, const std::string& kind = "leaf") {
  auto b = project::parse_block_text("@block lib.block\npurpose p\nkind    " + kind + "\n" + lines, "b.ksl");
  if (!b) FAIL(b.error().str());
  return *b;
}

std::string card_error(const std::string& lines) {
  auto b = project::parse_block_text("@block lib.block\npurpose p\nkind    leaf\n" + lines, "b.ksl");
  REQUIRE_FALSE(b);
  return b.error().str();
}

}  // namespace

TEST_CASE("claim: a predicate, its arguments, its conditions") {
  auto c = claim("displays(cli_option, long_help)");
  CHECK(c.pred == "displays");
  CHECK(c.args == std::vector<std::string>{"cli_option", "long_help"});
  CHECK(c.when.empty());
  CHECK(c.str() == "displays(cli_option, long_help)");

  auto w = claim("keeps(repeat_offsets) @streaming @multi_block @streaming");
  CHECK(w.when == std::vector<std::string>{"multi_block", "streaming"});  // sorted, each once
  CHECK(w.str() == "keeps(repeat_offsets) @multi_block @streaming");
}

TEST_CASE("claim: the notation of a task, 'when a & b', reads the same") {
  CHECK(claim("keeps(repeat_offsets) when multi_block & streaming") == claim("keeps(repeat_offsets) @streaming @multi_block"));
  CHECK(claim("  displays( a ,b )  ") == claim("displays(a, b)"));
}

TEST_CASE("claim: what cannot be read says where") {
  auto bad = [](std::string_view text) {
    auto c = project::parse_claim(text);
    REQUIRE_FALSE(c);
    return c.error().message;
  };
  CHECK(bad("").find("a claim is <predicate>(<word>, ...)") != std::string::npos);
  CHECK(bad("displays").find("(") != std::string::npos);
  CHECK(bad("displays(a").find(")") != std::string::npos);
  CHECK(bad("Displays(a)").find("Displays") != std::string::npos);
  CHECK(bad("displays()").find("displays") != std::string::npos);
  CHECK(bad("displays(a, )").find("displays") != std::string::npos);
  CHECK(bad("displays(a, B)").find("'B'") != std::string::npos);
  CHECK(bad("displays(a) @").find("condition") != std::string::npos);
  CHECK(bad("displays(a) verbose").find("verbose") != std::string::npos);
  CHECK(bad("displays(a) when").find("condition") != std::string::npos);
  auto at = project::parse_claim("displays(a, B)");
  REQUIRE_FALSE(at);
  CHECK(at.error().loc.col == 13);  // counted from 1 inside the claim
}

TEST_CASE("claim: the lines of a part on a card") {
  auto b = card(
      "area    defines=format implements=decompressor,dictionary\n"
      "part    sequences code=91ab03cefe12aa01 ZSTD_decodeSequence ZSTD_execSequence\n"
      "part    rest zstd_decompress_block.c\n"
      "give    sequences.G1 decodes(sequences_section) ev=ZSTD_decodeSequence,ZSTD_execSequence at=4f2a91c03b77e1d0\n"
      "give    sequences.G2 keeps(repeat_offsets) @multi_block src=test ev=ZSTD_decodeSequence at=77d0c1aa52be9f13 rely=A1 kill=0.80\n"
      "give    rest.G1 computes(checksum) kind=impl doubt=\"the last block is skipped\"\n"
      "need    sequences.A1 builds(fse_table) by=lib.fse:table.G2\n"
      "proof   sequences.G2 \"decoder: repeat offsets survive a block\"\n");
  REQUIRE(b.areas.size() == 1);
  CHECK(b.areas[0].defines == std::vector<std::string>{"format"});
  CHECK(b.areas[0].implements == std::vector<std::string>{"decompressor", "dictionary"});
  REQUIRE(b.parts.size() == 2);
  CHECK(b.parts[0].name == "sequences");
  CHECK(b.parts[0].code == "91ab03cefe12aa01");
  CHECK(b.parts[0].units == std::vector<std::string>{"ZSTD_decodeSequence", "ZSTD_execSequence"});
  CHECK(b.parts[1].code.empty());
  REQUIRE(b.gives.size() == 3);
  CHECK(b.gives[0].ref() == "sequences.G1");
  CHECK(b.gives[0].trust == "code");  // the default is not written
  CHECK(b.gives[0].evidence == std::vector<std::string>{"ZSTD_decodeSequence", "ZSTD_execSequence"});
  CHECK(b.gives[0].at == "4f2a91c03b77e1d0");
  CHECK_FALSE(b.gives[0].inner);
  CHECK(b.gives[1].trust == "test");
  CHECK(b.gives[1].rely == "A1");
  CHECK(b.gives[1].kill == doctest::Approx(0.8));
  CHECK(b.gives[1].claim.when == std::vector<std::string>{"multi_block"});
  CHECK(b.gives[2].inner);
  CHECK(b.gives[2].doubt == "the last block is skipped");
  REQUIRE(b.needs.size() == 1);
  CHECK(b.needs[0].ref() == "sequences.A1");
  CHECK(b.needs[0].by == "lib.fse:table.G2");
  REQUIRE(b.proofs.size() == 1);
  CHECK(b.proofs[0].ref() == "sequences.G2");
  CHECK(b.proofs[0].test == "decoder: repeat offsets survive a block");
}

TEST_CASE("claim: a part may name nothing, it takes what no other part names") {
  auto b = card("part    all\n");
  REQUIRE(b.parts.size() == 1);
  CHECK(b.parts[0].units.empty());
}

TEST_CASE("claim: a long list of functions goes on in a second line of the same part") {
  std::string units;
  for (int i = 0; i < 30; ++i) units += " a_function_with_a_long_name_" + std::to_string(i);
  auto b = card("part    long" + units + "\n");
  REQUIRE(b.parts.size() == 1);
  CHECK(b.parts[0].units.size() == 30);
  const auto text = project::write_block(b);
  std::size_t lines = 0;
  for (std::size_t at = 0; (at = text.find("\npart    long ", at)) != std::string::npos; ++at) ++lines;
  CHECK(lines > 1);
  std::size_t longest = 0, start = 0;
  while (start < text.size()) {
    const auto end = text.find('\n', start);
    longest = std::max(longest, end - start);
    start = end + 1;
  }
  CHECK(longest <= 180);
  auto again = project::parse_block_text(text, "b.ksl");
  REQUIRE(again);
  CHECK(again->parts.size() == 1);
  CHECK(again->parts[0].units == b.parts[0].units);
  CHECK(project::write_block(*again) == text);
}

TEST_CASE("claim: names that KSL would read otherwise are quoted") {
  auto b = card("");
  project::PartDecl p;
  p.name = "ops";
  p.units = {"operator<", "operator==", "Map::operator[]", "operator()", "with space.py", "plain"};
  b.parts.push_back(p);
  project::Give g;
  g.part = "ops";
  g.id = 1;
  g.claim = claim("computes(order)");
  g.evidence = {"operator<", "operator=="};
  b.gives.push_back(g);
  const auto text = project::write_block(b);
  auto again = project::parse_block_text(text, "b.ksl");
  REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
  CHECK(again->parts[0].units == p.units);
  CHECK(again->gives[0].evidence == g.evidence);
  CHECK(project::write_block(*again) == text);
}

TEST_CASE("claim: a wrong line of a part names the line and what it should be") {
  CHECK(card_error("part    Upper f\n").find("b.ksl:4") != std::string::npos);
  CHECK(card_error("give    G1 decodes(a)\n").find("<part>.G<n>") != std::string::npos);
  CHECK(card_error("give    s.A1 decodes(a)\n").find("<part>.G<n>") != std::string::npos);
  CHECK(card_error("give    s.G0 decodes(a)\n").find("<part>.G<n>") != std::string::npos);
  CHECK(card_error("give    s.G1\n").find("a claim is") != std::string::npos);
  CHECK(card_error("give    s.G1 decodes(a) src=rumour\n").find("src=") != std::string::npos);
  CHECK(card_error("give    s.G1 decodes(a) kind=other\n").find("kind=") != std::string::npos);
  CHECK(card_error("give    s.G1 decodes(a) kill=2\n").find("kill=") != std::string::npos);
  CHECK(card_error("give    s.G1 decodes(a) colour=red\n").find("colour") != std::string::npos);
  CHECK(card_error("need    s.G1 decodes(a)\n").find("<part>.A<n>") != std::string::npos);
  CHECK(card_error("need    s.A1 decodes(a) by=Some:where\n").find("by=") != std::string::npos);
  CHECK(card_error("proof   s.G1\n").find("test") != std::string::npos);
  CHECK(card_error("area    format\n").find("defines=") != std::string::npos);
}

TEST_CASE("claim: a need met outside the project says so") {
  auto b = card("need    s.A1 reads(clock) by=outside\n");
  CHECK(b.needs[0].by == "outside");
  CHECK(project::write_block(b).find("by=outside") != std::string::npos);
}

TEST_CASE("claim: a card without its formula is the card it was before") {
  const std::string plain = "@block lib.block\npurpose p\nkind    leaf\ninv     never fails\nhist    T-0001 first\n";
  auto b = project::parse_block_text(
      "@block lib.block\npurpose p\nkind    leaf\ninv     never fails\narea    defines=format\npart    all code=91ab03cefe12aa01\n"
      "give    all.G1 decodes(a)\nneed    all.A1 reads(b)\nproof   all.G1 \"t\"\nhist    T-0001 first\n",
      "b.ksl");
  REQUIRE(b);
  CHECK(b->has_formula());
  CHECK(project::write_block(project::without_formula(*b)) == plain);
  CHECK_FALSE(project::without_formula(*b).has_formula());
}

TEST_CASE("claim: when the tests are enough to trust a guarantee") {
  CHECK(project::tests_vouch(0.5, 0.5));
  CHECK_FALSE(project::tests_vouch(0.49, 0.79));
  CHECK(project::tests_vouch(0.2, 0.8));    // what the others notice breaks another promise of the same functions
  CHECK_FALSE(project::tests_vouch(0, 1));  // a test that passes whatever the code does
}
