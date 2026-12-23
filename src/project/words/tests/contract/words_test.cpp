#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/project/words.hpp"

using namespace kk;
using project::Kinship;

namespace {

constexpr std::string_view kZstd = R"ksl(# checked by hand
@words zstd
type    data "any bytes"
type    compressed_data is=data "bytes this program packed"
type    zstd_frame is=compressed_data "a zstd frame (RFC 8878)"
type    frame_header of=zstd_frame "magic, window, content size, dictionary, flags"
type    window_size of=frame_header "how far back a match may point"
type    block of=zstd_frame "a block of a frame"
type    cli_option "an option of the program"
type    long_option is=cli_option "--word"
type    command_line "what the user types"  # the shell splits it
type    long_help "the text of --help"
type    man_page "zstd.1"
cond    any_block "some number of blocks"
cond    single_block is=any_block "the data is one block"
cond    multi_block is=any_block not=single_block "the data spans several blocks"
cond    huge_input is=multi_block "more than 2 GB"
pred    shrinks(in, out) "turns X into a smaller Y"
area    format "the zstd format"
area    cli "the program"
rule    C1 on=add,change parses(cli_option, command_line) => displays(cli_option, long_help) documents(cli_option, man_page) "an option is described where users look"
)ksl";

project::Dictionary dictionary(std::string_view text) {
  auto d = project::parse_words(text, "words.ksl");
  if (!d) FAIL(d.error().str());
  return *d;
}

std::string parse_error(std::string_view line) {
  auto d = project::parse_words("@words x\n" + std::string(line) + "\n", "words.ksl");
  REQUIRE_FALSE(d);
  return d.error().str();
}

std::vector<std::string> codes(const std::vector<project::FormulaIssue>& issues) {
  std::vector<std::string> out;
  for (const auto& i : issues) out.push_back(i.code);
  return out;
}

bool says(const std::vector<project::FormulaIssue>& issues, std::string_view code, std::string_view text) {
  return std::ranges::any_of(issues, [&](const auto& i) { return i.code == code && i.message.find(text) != std::string::npos; });
}

}  // namespace

TEST_CASE("words: a dictionary reads and writes back the same bytes") {
  CHECK(project::write_words(dictionary(kZstd)) == kZstd);
  // Empty lines divide it into groups: a word that comes to them leaves them as they are.
  const std::string groups = "@words shop\n\n# what is sold\ntype    item \"a thing\"\ntype    price of=item \"what it costs\"\n\n# who buys\ntype    buyer \"a person\"\n\ncond    empty \"nothing is there\"\n";
  CHECK(project::write_words(dictionary(groups)) == groups);
}

TEST_CASE("words: a wrong line says what it should be") {
  CHECK(parse_error("type Upper \"x\"").find("words.ksl:2") != std::string::npos);
  CHECK(parse_error("type a").find("\"what it means\"") != std::string::npos);
  CHECK(parse_error("type a not=b \"x\"").find("not=") != std::string::npos);  // only conditions exclude each other
  CHECK(parse_error("cond a of=b \"x\"").find("of=") != std::string::npos);    // a condition has no parts
  CHECK(parse_error("pred p \"x\"").find("p(") != std::string::npos);
  CHECK(parse_error("pred p(in, maybe) \"x\"").find("maybe") != std::string::npos);
  CHECK(parse_error("rule C1 parses(a, b) \"x\"").find("=>") != std::string::npos);
  CHECK(parse_error("rule C1 on=never parses(a, b) => stores(a) \"x\"").find("never") != std::string::npos);
  CHECK(parse_error("word a \"x\"").find("word") != std::string::npos);
}

TEST_CASE("words: a kind of, a part of") {
  const project::Words w(dictionary(kZstd));
  CHECK(w.sub("zstd_frame", "zstd_frame"));
  CHECK(w.sub("zstd_frame", "data"));
  CHECK_FALSE(w.sub("data", "zstd_frame"));
  CHECK_FALSE(w.sub("frame_header", "zstd_frame"));  // a part is no kind
  CHECK(w.within("frame_header", "zstd_frame"));
  CHECK(w.within("window_size", "zstd_frame"));
  CHECK(w.within("frame_header", "data"));  // a part of a kind of data
  CHECK_FALSE(w.within("zstd_frame", "data"));
  CHECK_FALSE(w.within("zstd_frame", "zstd_frame"));
  CHECK(w.parts_of("zstd_frame") == std::vector<std::string>{"block", "frame_header"});
  CHECK(w.parts_of("block").empty());
  CHECK_FALSE(w.sub("nothing", "data"));
  CHECK(w.find("nothing") == nullptr);
}

TEST_CASE("words: conditions that cannot hold together, and what is a kind of them") {
  const project::Words w(dictionary(kZstd));
  CHECK(w.excludes("multi_block", "single_block"));
  CHECK(w.excludes("single_block", "multi_block"));  // written once, holds both ways
  CHECK(w.excludes("huge_input", "single_block"));
  CHECK(w.excludes("single_block", "huge_input"));
  CHECK_FALSE(w.excludes("any_block", "single_block"));
  CHECK_FALSE(w.excludes("multi_block", "huge_input"));
}

TEST_CASE("words: the standard predicates and their kinship") {
  const project::Words w;
  const auto roles = [&](std::string_view name) {
    std::string out;
    const auto* p = w.predicate(name);
    if (p == nullptr) return std::string("none");
    for (auto r : p->roles) out += r == project::ArgRole::In ? "in " : r == project::ArgRole::Out ? "out " : "inv ";
    return out;
  };
  CHECK(roles("parses") == "in in ");
  CHECK(roles("displays") == "in inv ");
  CHECK(roles("documents") == "in inv ");
  CHECK(roles("stores") == "in ");
  CHECK(roles("sets") == "in in ");
  CHECK(roles("accepts") == "in ");
  CHECK(roles("encodes") == "out ");
  CHECK(roles("decodes") == "in ");
  CHECK(roles("verifies") == "in ");
  CHECK(roles("computes") == "out ");
  CHECK(roles("keeps") == "in ");
  CHECK(roles("reports") == "in in ");
  CHECK(roles("reads") == "in ");
  CHECK(roles("writes") == "in ");
  CHECK(roles("builds") == "out ");
  CHECK(roles("measures") == "out ");
  CHECK(w.kinship("displays", "displays") == Kinship::Same);
  CHECK(w.kinship("displays", "reports") == Kinship::Sub);
  CHECK(w.kinship("reports", "displays") == Kinship::Super);
  CHECK(w.kinship("displays", "documents") == Kinship::Sibling);
  CHECK(w.kinship("displays", "stores") == Kinship::None);
  CHECK(w.kinship("displays", "unknown") == Kinship::None);
  CHECK(project::check_words(w).empty());
}

TEST_CASE("words: a project adds predicates and may change a standard one") {
  const project::Words w(dictionary("@words x\npred shrinks(in, out) \"turns X into a smaller Y\"\npred stores(inv) \"holds exactly X\"\n"));
  REQUIRE(w.predicate("shrinks") != nullptr);
  CHECK(w.predicate("shrinks")->roles.size() == 2);
  CHECK(w.predicate("stores")->roles[0] == project::ArgRole::Inv);
  CHECK(w.predicate("parses") != nullptr);
}

TEST_CASE("words: what is wrong in a dictionary") {
  auto check = [](std::string_view lines) { return project::check_words(project::Words(dictionary("@words x\n" + std::string(lines)))); };
  CHECK(codes(check("type a \"x\"\ntype a \"y\"\n")) == std::vector<std::string>{"G05"});
  CHECK(codes(check("type a is=b \"x\"\ntype b is=a \"y\"\n")) == std::vector<std::string>{"G08"});
  CHECK(codes(check("type a is=b \"x\"\ntype b of=a \"y\"\n")) == std::vector<std::string>{"G08"});
  CHECK(codes(check("type a is=a \"x\"\n")) == std::vector<std::string>{"G08"});
  CHECK(says(check("type a is=nobody \"x\"\n"), "G09", "nobody"));
  CHECK(says(check("type a \"x\"\ncond c is=a \"y\"\n"), "G10", "'a'"));
  CHECK(says(check("cond c \"x\"\ntype a is=c \"y\"\n"), "G10", "'c'"));
  CHECK(says(check("cond c \"x\"\ncond d is=c not=c \"y\"\n"), "G10", "'c'"));  // a kind of c cannot exclude c
  CHECK(says(check("pred p(in) is=reports \"x\"\n"), "G02", "reports"));
  CHECK(says(check("pred p(in) is=nobody \"x\"\n"), "G01", "nobody"));
  CHECK(says(check("type a \"x\"\nrule C1 stores(b) => reads(a) \"y\"\n"), "G03", "'b'"));
  CHECK(says(check("area a \"x\"\narea a \"y\"\n"), "G05", "'a'"));
  CHECK(check("type a \"x\"\ntype b of=a \"y\"\ncond c \"z\"\ncond d not=c \"v\"\nrule C1 on=add stores(a) @c => reads(b) \"y\"\n").empty());
}

TEST_CASE("words: what is wrong in a card") {
  const project::Words w(dictionary(kZstd));
  auto check = [&](const std::string& lines) {
    auto b = project::parse_block_text("@block lib.x\npurpose p\nkind leaf\n" + lines, "b.ksl");
    if (!b) FAIL(b.error().str());
    return project::check_formula(w, *b);
  };
  const std::string part = "part m code=91ab03cefe12aa01 f\n";
  const std::string ok = "give m.G1 decodes(zstd_frame) ev=f at=91ab03cefe12aa01\n";
  CHECK(check(part + ok).empty());
  CHECK(says(check(part + ok + "give m.G2 eats(zstd_frame) ev=f\n"), "G01", "eats"));
  CHECK(says(check(part + ok + "give m.G2 decodes(zstd_frame, block) ev=f\n"), "G02", "decodes"));
  CHECK(says(check(part + ok + "give m.G2 decodes(gzip_frame) ev=f\n"), "G03", "gzip_frame"));
  CHECK(says(check(part + ok + "give m.G2 decodes(zstd_frame) @gzip ev=f\n"), "G03", "gzip"));
  CHECK(says(check(part + ok + "give m.G2 decodes(multi_block) ev=f\n"), "G04", "multi_block"));
  CHECK(says(check(part + ok + "give m.G2 decodes(zstd_frame) @block ev=f\n"), "G04", "block"));
  CHECK(says(check(part + ok + "give m.G1 decodes(block) ev=f\n"), "G05", "m.G1"));
  CHECK(says(check(part + ok + "need m.A1 reads(data)\nneed m.A1 reads(block)\n"), "G05", "m.A1"));
  CHECK(says(check(ok), "G06", "'m'"));
  CHECK(says(check(part + "part n f\n" + ok), "G06", "'f'"));
  CHECK(says(check(part + ok + "proof m.G7 \"t\"\n"), "G06", "m.G7"));
  CHECK(says(check(part + "give m.G1 decodes(zstd_frame) ev=f rely=\"A1 &\"\n"), "G07", "rely"));
  CHECK(says(check(part + "give m.G1 decodes(zstd_frame) ev=f rely=A9\n"), "G07", "A9"));
  CHECK(says(check("area defines=cooking\n"), "G11", "cooking"));
  CHECK(says(check(part + "give m.G1 decodes(zstd_frame)\n"), "G20", "m.G1"));
  CHECK(check(part + "give m.G1 decodes(zstd_frame) src=human\n").empty());
  CHECK(says(check(part + "give m.G1 decodes(zstd_frame) kind=impl ev=f\n"), "G21", "'m'"));
  std::string many = part;
  for (int i = 1; i <= 26; ++i) many += "give m.G" + std::to_string(i) + " decodes(zstd_frame) ev=f\n";
  CHECK(says(check(many), "G22", "26"));
}

TEST_CASE("words: an unknown word is said once a card, with the word that looks like it") {
  const project::Words w(dictionary(kZstd));
  auto b = project::parse_block_text("@block x\npurpose p\nkind leaf\npart m f\ngive m.G1 decodes(zst_frame) ev=f\ngive m.G2 reads(zst_frame) ev=f\n", "b.ksl");
  REQUIRE(b);
  const auto issues = project::check_formula(w, *b);
  REQUIRE(issues.size() == 1);
  CHECK(issues[0].code == "G03");
  CHECK(issues[0].severity == 'E');
  CHECK(issues[0].line == 5);
  CHECK(issues[0].message.find("zstd_frame") != std::string::npos);
}

TEST_CASE("words: new words join a dictionary, a word with another meaning is a conflict for a human") {
  auto d = dictionary(kZstd);
  auto word = [](std::string name, std::vector<std::string> is, std::string desc) {
    project::Word w;
    w.name = std::move(name);
    w.is = std::move(is);
    w.desc = std::move(desc);
    return w;
  };
  const auto conflicts = project::merge_words(d, {word("sequence", {"data"}, "a match and its literals"), word("zstd_frame", {"compressed_data"}, "said otherwise"),
                                                  word("block", {"data"}, "a storage block")});
  REQUIRE(conflicts.size() == 1);
  CHECK(conflicts[0].name == "block");
  const project::Words w(d);
  CHECK(w.sub("sequence", "data"));
  CHECK(w.within("block", "zstd_frame"));  // the meaning it had stays
  CHECK(w.find("zstd_frame")->desc == "a zstd frame (RFC 8878)");
}

TEST_CASE("words: what a guarantee relies on is a formula without a not") {
  auto r = project::parse_rely("A1 & (A2 | lib.fse:table.G2) & other.G3", "seq");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  std::vector<std::string> refs;
  for (const auto& x : r->refs()) refs.push_back(x.str());
  CHECK(refs == std::vector<std::string>{"seq.A1", "seq.A2", "lib.fse:table.G2", "other.G3"});
  auto holds = [&](std::vector<std::string> gone) {
    return r->holds([&](const project::ClaimRef& x) { return std::ranges::find(gone, x.str()) == gone.end(); });
  };
  CHECK(holds({}));
  CHECK_FALSE(holds({"seq.A1"}));
  CHECK(holds({"seq.A2"}));
  CHECK_FALSE(holds({"seq.A2", "lib.fse:table.G2"}));
  CHECK_FALSE(holds({"other.G3"}));
  for (const char* bad : {"", "A1 &", "& A1", "(A1", "A1)", "A1 A2", "!A1", "A1 || A2", "B1", "a:b"}) CHECK_FALSE(project::parse_rely(bad, "seq"));
}
