#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/trial_tasks.hpp"
#include "kk/analysis/cpp_facts.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/git_repo.hpp"

using namespace kk;
using namespace kk::agents;
using base::contains;

namespace {

struct Cpp final : analysis::ICodeAnalyzer {
  analysis::FileFacts analyze(const analysis::CodeFile& file, std::string_view content) override { return analysis::analyze_cpp(content, file.role == "api"); }
  analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
};

std::string card(const std::string& id, const std::string& fn) { return "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  any\nfn      " + fn + "(n) -> int\n"; }
std::string api(const std::string& fn) { return "#pragma once\nint " + fn + "(int n);\n"; }
std::string code(const std::string& header, const std::string& fn) { return "#include \"" + header + "\"\nint " + fn + "(int n) { return n; }\n"; }

// Three areas: io (read_frame, write_frame), codec (decode_block), app (start_all).
struct Repo {
  Repo()
      : p({{"io/block.ksl", "@block io\npurpose files\nkind    group\n"},
           {"io/read/block.ksl", card("io.read", "read_frame")},
           {"io/read/api/read.hpp", api("read_frame")},
           {"io/read/impl/read.cpp", code("read.hpp", "read_frame")},
           {"io/write/block.ksl", card("io.write", "write_frame")},
           {"io/write/api/write.hpp", api("write_frame")},
           {"io/write/impl/write.cpp", code("write.hpp", "write_frame")},
           {"codec/block.ksl", card("codec", "decode_block")},
           {"codec/api/codec.hpp", api("decode_block")},
           {"codec/impl/codec.cpp", code("codec.hpp", "decode_block")},
           {"app/block.ksl", card("app", "start_all")},
           {"app/api/app.hpp", api("start_all")},
           {"app/impl/app.cpp", code("app.hpp", "start_all")}}) {
    test::git(p.path(), {"init", "-q", "-b", "main"});
    plan.name = "toy";
    plan.repository = p.path().string();
    plan.base = commit("the base");
    plan.tasks_least = 2;
    plan.tasks_most = 8;
  }
  std::string commit(const std::string& message) const { return test::commit(p.path(), message); }
  // Another body for the function of a block: a change of its code.
  void change(const std::string& file) { p.edit(file, "return n", "return 1 + n"); }
  TrialChoice choose() {
    plan.last = test::git(p.path(), {"rev-parse", "HEAD"});
    const test::TempDir at("trialbase");
    test::git(p.path(), {"worktree", "add", "-q", "--detach", (at / "tree").string(), plan.base});
    auto schema = project::load_schema(at / "tree");
    REQUIRE(schema);
    const auto graph = analysis::build_units(*schema, test::CodeProject::facts(*schema));
    const auto a = guarantees::assemble(*schema, graph);
    Cpp analyzer;
    auto c = choose_tasks(plan, a, analyzer);
    test::git(p.path(), {"worktree", "remove", "--force", (at / "tree").string()});
    REQUIRE_MESSAGE(c, (c ? "" : c.error().message));
    return *c;
  }
  test::CodeProject p;
  TrialPlan plan;
};

std::string why(const TrialChoice& c, const std::string& title) {
  for (const auto& s : c.skipped) {
    if (s.title == title) return s.why;
  }
  return "not there";
}

}  // namespace

TEST_CASE("trial: a commit is a task with its text, what had to change and the tests that came with it") {
  Repo r;
  r.change("codec/impl/codec.cpp");
  test::write(r.p.path() / "tests/codec_check.sh", "exit 0\n");
  test::write(r.p.path() / "docs.md", "words\n");
  const auto id = r.commit("Fix the decoder for empty blocks\n\nA block of zero bytes crashed decode_block.\n\nSigned-off-by: Some One <o@t>\nReviewed-by: O <o@t>\n");
  r.change("io/read/impl/read.cpp");
  r.change("io/write/impl/write.cpp");
  r.commit("Support frames without a size");
  const auto c = r.choose();
  REQUIRE(c.tasks.size() == 2);
  const auto& t = c.tasks[0];
  CHECK(t.id == "t01");
  CHECK(t.commit == id);
  CHECK(t.kind == "repair");
  CHECK(t.text == "Fix the decoder for empty blocks\n\nA block of zero bytes crashed decode_block.");
  CHECK(t.truth == std::vector<std::string>{"codec"});
  CHECK(t.functions == std::vector<std::string>{"decode_block"});
  CHECK(t.tells == std::vector<std::string>{"decode_block"});
  CHECK(t.tests == std::vector<std::string>{"tests/codec_check.sh"});
  CHECK(t.area == "codec");
  CHECK(c.tasks[1].kind == "add");
  CHECK(c.tasks[1].truth == std::vector<std::string>{"io.read", "io.write"});
  CHECK(c.tasks[1].area == "io");
  CHECK(c.tasks[1].tells.empty());
  CHECK(c.tasks[1].tests.empty());
}

TEST_CASE("trial: a commit that is no task is left out with its reason") {
  Repo r;
  test::write(r.p.path() / "docs.md", "words\n");
  r.commit("Explain the frames in the manual");
  test::write(r.p.path() / "tests/read_test.cpp", "int main() { return 0; }\n");
  r.commit("Check the reader with an empty file");
  test::write(r.p.path() / "tools/gen.cpp", "int make_table(int n) { return n; }\n");
  r.commit("Make the table with a tool of its own");
  r.p.edit("app/impl/app.cpp", "int start_all", "// starts\nint start_all");
  r.commit("Say what the start does here");
  r.change("app/impl/app.cpp");
  r.commit("refactor(app): start in one place only");
  r.p.edit("app/impl/app.cpp", "1 + n", "n + 1");
  r.commit("lib: rename what the start returns");
  r.p.edit("app/impl/app.cpp", "n + 1", "n + 2");
  r.commit("more work");
  r.p.edit("app/impl/app.cpp", "n + 2", "n + 3");
  r.commit("Revert \"start in one place only\"");
  r.p.edit("app/impl/app.cpp", "n + 3", "n + 4");
  r.commit("Start faster when nothing is configured");
  const auto c = r.choose();
  CHECK(why(c, "Explain the frames in the manual") == "no code");
  CHECK(why(c, "Check the reader with an empty file") == "only tests");
  CHECK(why(c, "Make the table with a tool of its own") == "outside of the blocks");
  CHECK(contains(why(c, "Say what the start does here"), "no function changed"));
  CHECK(contains(why(c, "refactor(app): start in one place only"), "(refactor)"));
  CHECK(contains(why(c, "lib: rename what the start returns"), "(rename)"));
  CHECK(why(c, "more work") == "its description says too little");
  CHECK(why(c, "Revert \"start in one place only\"") == "takes another commit back");
  REQUIRE(c.tasks.size() == 1);
  CHECK(c.tasks[0].kind == "change");
  const auto md = to_markdown(r.plan, c);
  INFO(md);
  CHECK(contains(md, "1 tasks, 8 commits left out"));
  CHECK(contains(md, "Fewer than the 2 that were announced"));
  CHECK(contains(md, "- only tests: 1"));
}

TEST_CASE("trial: no area gives more than its share, and the choice ends when there are enough") {
  Repo r;
  r.plan.tasks_most = 4;
  for (int i = 0; i < 4; ++i) {
    r.p.edit("codec/impl/codec.cpp", "return ", "return 1 + ");
    r.commit("Fix the decoder once more, part " + std::to_string(i));
  }
  r.change("app/impl/app.cpp");
  r.commit("Fix the start of the program");
  r.change("io/read/impl/read.cpp");
  r.commit("Fix the reader of the frames");
  r.change("io/write/impl/write.cpp");
  r.commit("Fix the writer of the frames");
  const auto c = r.choose();
  REQUIRE(c.tasks.size() == 4);
  CHECK(c.tasks[0].area == "codec");
  CHECK(c.tasks[1].area == "codec");
  CHECK(c.tasks[2].area == "app");
  CHECK(c.tasks[3].area == "io");
  CHECK(why(c, "Fix the decoder once more, part 2") == "codec has its share of the tasks");
  CHECK(why(c, "Fix the writer of the frames") == "not there");  // nobody looked at it any more
}
