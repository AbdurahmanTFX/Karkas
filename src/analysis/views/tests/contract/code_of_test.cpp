#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("code_of: one function of a block with its file and lines, the definition before the declaration") {
  test::FixtureCopy p{"wavkit"};
  test::write(p / "blocks/stream/ring/impl/extra.cpp", "int helper(int a) {\n  return a;\n}\n\nint second() { return helper(1); }\n");
  auto i = analysis::Index::open(p.path());
  REQUIRE(i);
  REQUIRE((*i)->update());
  auto one = analysis::Views(**i).code_of("stream.ring", "helper");
  REQUIRE(one);
  CHECK(*one == "blocks/stream/ring/impl/extra.cpp:1-3\nint helper(int a) {\n  return a;\n}\n");
  // A group: the blocks inside it are searched too.
  CHECK(analysis::Views(**i).code_of("stream", "helper"));
  // Without a name: what there is, no code.
  auto list = analysis::Views(**i).code_of("stream.ring", "");
  REQUIRE(list);
  CHECK(base::contains(*list, "blocks/stream/ring/impl/extra.cpp"));
  CHECK_FALSE(base::contains(*list, "return a"));
  // What is not there is said, not guessed.
  auto none = analysis::Views(**i).code_of("stream.ring", "nothing_like_it");
  REQUIRE_FALSE(none);
  CHECK(base::contains(none.error().message, "stream.ring"));
  CHECK_FALSE(analysis::Views(**i).code_of("no.block", "helper"));
}

TEST_CASE("code_of: what the list names is found, whatever its head looks like (T-0044)") {
  test::FixtureCopy p{"wavkit"};
  test::write(p / "blocks/stream/ring/impl/old.c",
              "int kr(a, b)\nint a;\nint b;\n{\n  return a + b;\n}\n\nint (brack)(int a)\n{\n  return a;\n}\n\nint (*get_op(int which))(int)\n{\n  return brack;\n}\n");
  struct Reader : analysis::ICodeAnalyzer {
    analysis::FileFacts analyze(const analysis::CodeFile& f, std::string_view text) override { return analysis::analyze_cpp(text, f.role == "api", f.path); }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
  } reader;
  auto i = analysis::Index::open(p.path());
  REQUIRE(i);
  REQUIRE((*i)->update({false, &reader}));
  const auto list = analysis::Views(**i).code_of("stream.ring", "");
  REQUIRE(list);
  const std::vector<std::pair<std::string, std::string>> wanted = {{"kr", "1-6\nint kr(a, b)"}, {"brack", "8-11\nint (brack)(int a)"}, {"get_op", "13-16\nint (*get_op(int which))(int)"}};
  for (const auto& [name, head] : wanted) {
    CHECK_MESSAGE(base::contains(*list, name), *list);
    const auto one = analysis::Views(**i).code_of("stream.ring", name);
    REQUIRE_MESSAGE(one, name);
    CHECK_MESSAGE(one->starts_with("blocks/stream/ring/impl/old.c:" + head), *one);
  }
  // Beside another one of its name whose head is as most are.
  test::write(p / "blocks/stream/ring/impl/two.cpp", "int get_it(long a);\nint get_it(long a) { return 1; }\nint (*get_it(int which))(int) { return nullptr; }\nint get_it(char a) { return 2; }\n");
  REQUIRE((*i)->update({false, &reader}));
  const auto all = analysis::Views(**i).code_of("stream.ring", "get_it");
  REQUIRE(all);
  const std::string at = "blocks/stream/ring/impl/two.cpp:";
  CHECK_MESSAGE(*all == at + "2-2\nint get_it(long a) { return 1; }\n" + at + "3-3\nint (*get_it(int which))(int) { return nullptr; }\n" + at + "4-4\nint get_it(char a) { return 2; }\n", *all);
}
