#include <doctest/doctest.h>
#include <fmt/format.h>

#include "kk/agents/brief.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/roles.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;

namespace {

struct BriefRig {
  test::FixtureCopy p{"wavkit"};
  project::Schema schema;
  std::unique_ptr<analysis::Index> idx;
  BriefRig() {
    auto s = project::load_schema(p.path());
    REQUIRE(s);
    schema = std::move(*s);
    auto i = analysis::Index::open(p.path());
    REQUIRE(i);
    idx = std::move(*i);
    REQUIRE(idx->update());
  }
};

void git(const std::filesystem::path& dir, std::vector<std::string> args) {
  std::vector<std::string> argv = {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t"};
  argv.insert(argv.end(), args.begin(), args.end());
  auto r = base::run({argv, dir, std::chrono::seconds(30)});
  REQUIRE(r);
  REQUIRE_MESSAGE(r->ok(), r->output);
}

}  // namespace

TEST_CASE("brief: everything Karkas knows about the block, [fill] lines for the delegating model") {
  BriefRig rig;
  auto cfg = test::test_config();
  auto b = agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp.chain");
  REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
  INFO(*b);
  CHECK(b->starts_with("# Brief for karkas-cheap (m-cheap) — block dsp.chain"));
  CHECK(base::contains(*b, "Task: [fill:"));
  CHECK(base::contains(*b, "Spec: [fill:"));
  CHECK(base::contains(*b, "Done when: [fill:"));
  CHECK(base::contains(*b, "blocks/dsp/chain/impl/"));                        // files to change
  CHECK(base::contains(*b, "- an empty chain passes frames through unchanged"));  // guarantees
  CHECK(base::contains(*b, "dsp.gain [blocks/dsp/gain/api/]: process(Frame[]) -> void"));  // api it may use
  CHECK(base::contains(*b, "stream.ring"));                                   // data input supplier
  CHECK(base::contains(*b, "kk_run_tests dsp.chain"));
  CHECK(base::contains(*b, "Do not touch"));
  CHECK(base::contains(*b, "Project rules:"));
  auto t = agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp.chain", "add a bypass switch");
  CHECK(base::contains(*t, "Task: add a bypass switch"));
  CHECK_FALSE(base::contains(*b, "What its parts guarantee"));
  // With formulas (docs/adr/0095): what others rely on, without how it is done inside.
  test::write(rig.p / "words.ksl", "@words wavkit\ntype samples \"the numbers of a sound\"\n");
  const auto card = rig.p / "blocks/dsp/chain/block.ksl";
  test::write(card, test::read(card) + "part chain\ngive chain.G1 computes(samples) ev=process\ngive chain.G2 keeps(samples) kind=impl ev=process\n");
  const auto s = project::load_schema(rig.p.path());
  REQUIRE(s);
  const auto f = agents::make_brief(rig.p.path(), *s, cfg, rig.idx->snapshot(), {}, "dsp.chain");
  REQUIRE(f);
  CHECK(base::contains(*f, "What its parts guarantee"));
  CHECK(base::contains(*f, "  chain.G1 computes(samples)\n"));
  CHECK_FALSE(base::contains(*f, "chain.G2"));
  CHECK_FALSE(agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp"));  // a group
  CHECK_FALSE(agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "nowhere"));
}

TEST_CASE("review: guarantees, changes inside and outside the block, the diff, issues") {
  BriefRig rig;
  git(rig.p.path(), {"init", "-q"});
  git(rig.p.path(), {"add", "-A"});
  git(rig.p.path(), {"commit", "-q", "-m", "start"});
  auto impl = rig.p / "blocks/dsp/chain/impl/chain.cpp";
  test::write(impl, test::read(impl) + "// reviewed change\n");
  test::write(rig.p / "blocks/mix/impl/mix.cpp", test::read(rig.p / "blocks/mix/impl/mix.cpp") + "// stray\n");
  auto r = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(r);
  INFO(*r);
  CHECK(base::contains(*r, "[ ] an empty chain passes frames through unchanged"));
  CHECK(base::contains(*r, "blocks/dsp/chain/impl/chain.cpp"));
  CHECK(base::contains(*r, "Outside this block — justify or undo:\n  blocks/mix/impl/mix.cpp"));
  CHECK(base::contains(*r, "+// reviewed change"));
  CHECK_FALSE(base::contains(*r, "+// stray"));  // the diff is the block's own
  CHECK(base::contains(*r, "Issues of the block"));
  CHECK(base::contains(*r, "Accept only if"));
}

TEST_CASE("review: a file of the block is its own whatever letters its name has (T-0037)") {
  BriefRig rig;
  const auto impl = rig.p / "blocks/dsp/chain/impl";
  test::write(impl / "старый звук.cpp", "// one\n// two\n// three\n");
  test::write(impl / "мягкий звук.cpp", "// soft\n");
  git(rig.p.path(), {"init", "-q"});
  git(rig.p.path(), {"add", "-A"});
  git(rig.p.path(), {"commit", "-q", "-m", "start"});
  test::write(impl / "мягкий звук.cpp", "// softer\n");
  test::write(impl / "a new one.cpp", "// new\n");
  git(rig.p.path(), {"mv", "blocks/dsp/chain/impl/старый звук.cpp", "blocks/dsp/chain/impl/другой звук.cpp"});
  test::write(rig.p / "blocks/mix/impl/чужой файл.cpp", "// stray\n");
  const auto r = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(r);
  INFO(*r);
  CHECK(base::contains(*r, "M  blocks/dsp/chain/impl/мягкий звук.cpp\n"));
  CHECK(base::contains(*r, "?? blocks/dsp/chain/impl/a new one.cpp\n"));
  CHECK(base::contains(*r, "R  blocks/dsp/chain/impl/другой звук.cpp\n"));
  CHECK_FALSE(base::contains(*r, "старый звук.cpp\n  "));  // where it was is no change of its own
  CHECK(base::contains(*r, "Outside this block — justify or undo:\n  blocks/mix/impl/чужой файл.cpp\n"));
  CHECK(base::contains(*r, "+++ b/blocks/dsp/chain/impl/мягкий звук.cpp"));
  const auto outside = r->substr(r->find("Outside this block"));
  CHECK_FALSE(base::contains(outside.substr(0, outside.find("Diff of")), "chain"));
  // What git says to the person, in lines before its answer, is no change.
  git(rig.p.path(), {"config", "core.fsmonitor", "/nonexistent/hook"});
  const auto told = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(told);
  CHECK(base::contains(*told, "?? blocks/dsp/chain/impl/a new one.cpp\n"));
  CHECK(base::contains(*told, "Outside this block — justify or undo:\n  blocks/mix/impl/чужой файл.cpp\n"));
  CHECK_FALSE(base::contains(*told, "cannot exec"));
  CHECK(base::contains(*told, "Diff of the block's files:\ndiff --git a/"));
  const auto still = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.gain");  // nothing changed in it
  REQUIRE(still);
  CHECK_FALSE(base::contains(*still, "Diff of"));
  CHECK_FALSE(base::contains(*still, "cannot exec"));
  // And where it gives no answer that is said.
  git(rig.p.path(), {"config", "status.renames", "bogus"});
  const auto none = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(none);
  CHECK(base::contains(*none, "Changes: git does not say them ("));
  CHECK(base::contains(*none, "'bogus'"));
  CHECK_FALSE(base::contains(*none, "Outside this block"));
}

TEST_CASE("review: the diff is shown line by line as git gives it (T-0033)") {
  BriefRig rig;
  const auto file = rig.p / "blocks/dsp/chain/impl/steps.py";
  test::write(file, "def a():\n    if x:\n        b()\n\n    c()\n");
  git(rig.p.path(), {"init", "-q"});
  const auto before = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(before);
  CHECK(base::contains(*before, "Changes (since the last commit):\n"));
  CHECK_FALSE(base::contains(*before, "Diff of the block's files:\nfatal"));  // no commit: there is nothing to compare with
  CHECK(base::contains(*before, "Diff of the block's files: git gives none (fatal: "));
  git(rig.p.path(), {"add", "-A"});
  git(rig.p.path(), {"commit", "-q", "-m", "start"});
  test::write(file, "def a():\n    if x:\n        d()\n\n    c()\n");
  const auto r = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(r);
  CHECK(base::contains(*r, "\n def a():\n     if x:\n-        b()\n+        d()\n \n     c()\n"));
}

TEST_CASE("brief: the folders of a block are named as the project calls them, with the files in them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  const auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  const auto b = agents::make_brief(p.path(), *schema, test::test_config(), (*idx)->snapshot(), {}, "dsp.chain");
  REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
  CHECK_MESSAGE(base::contains(*b, "src/dsp/chain/code/chain.cpp"), *b);
  CHECK_MESSAGE(base::contains(*b, "dsp.gain [src/dsp/gain/include/]: process(Frame[]) -> void"), *b);
  const auto usual = test::usual_folders(*b);
  CHECK_MESSAGE(usual.empty(), usual);

  // What Karkas writes itself (the probe) is no stray change of the subagent there either.
  git(p.path(), {"init", "-q"});
  git(p.path(), {"add", "-A"});
  git(p.path(), {"commit", "-q", "-m", "start"});
  test::write(p / "src/shared/probe/include/probe.hpp", "// written anew by Karkas\n");
  test::write(p / "src/mix/code/mix.cpp", "// stray\n");
  const auto r = agents::make_review(p.path(), *schema, (*idx)->snapshot(), "dsp.chain");
  REQUIRE(r);
  CHECK_MESSAGE(base::contains(*r, "src/mix/code/mix.cpp"), *r);
  CHECK_FALSE_MESSAGE(base::contains(*r, "shared/probe"), *r);
}

TEST_CASE("brief: a role goes with the order of a block, for a subagent that knows nothing else") {
  BriefRig rig;
  const auto order = [&](const char* role, const char* block = "dsp.chain", const char* task = "") {
    const auto b = agents::make_brief(rig.p.path(), rig.schema, test::test_config(), rig.idx->snapshot(), {}, block, task, role);
    return b ? *b : "error: " + b.error().message;
  };
  const auto t = order("tester", "dsp.chain", "cover the empty chain");
  INFO(t);
  CHECK(t.starts_with("# Brief for a subagent: tester — block dsp.chain\n"));
  CHECK(base::contains(t, project::role_named(rig.p.path(), "tester")->text));
  CHECK(base::contains(t, "You may change: the tests of the block, nothing else."));
  CHECK(base::contains(t, "Task: cover the empty chain"));
  CHECK(base::contains(t, "- an empty chain passes frames through unchanged"));
  CHECK(base::contains(t, "Files of the block:\n"));
  CHECK_FALSE(base::contains(t, "Files you change"));
  CHECK_FALSE(base::contains(t, "karkas-cheap"));  // the chat names the model
  CHECK_FALSE(base::contains(t, "\nReport:"));       // the role says what to give back
  CHECK_FALSE(base::contains(t, "Visual result"));
  CHECK(base::contains(order("worker"), "You may change: this block, its code and its tests."));
  // A check, a cause or a test that fails is a result too: only who builds has to end with tests that pass.
  CHECK(base::contains(t, "Done when: [fill: observable checks]\n"));
  CHECK(base::contains(t, "\nFacts: [fill: "));
  CHECK_FALSE(base::contains(t, "\nSpec: "));
  CHECK(base::contains(t, "\nGuarantees:\n"));
  CHECK(base::contains(order("worker"), "and every guarantee below holds, the tests pass"));
  CHECK(base::contains(order("worker"), "\nSpec: [fill: "));
  CHECK(base::contains(order("architect"), "\nSpec: [fill: "));
  CHECK(base::contains(order("worker"), "Guarantees (one test each, written before the code):\n"));
  CHECK(base::contains(order("worker"), "Files you change:\n"));
  CHECK(base::contains(order("worker"), "Visual result"));
  CHECK(base::contains(order("finder"), "You may change: nothing. A trial goes into a folder outside of the project."));
  CHECK(base::contains(order("architect"), "You may change: the cards, over kk_propose_change. No code."));
  CHECK(order("painter").starts_with("error: no role painter: architect, worker,"));
  CHECK(order("tester", "nowhere") == "error: no block nowhere");
  // A role of the project, with its own rules.
  test::write(rig.p / ".karkas/roles/sound.md", "---\nfor: listens\nbase: checker\n---\nPlay every file once.\n");
  CHECK(base::contains(order("sound"), "\nPlay every file once.\n"));
}

TEST_CASE("brief: an order does not contradict its role, and says what to give back") {
  BriefRig rig;
  const auto order = [&](const char* role, const char* block = "dsp.chain") {
    const auto b = agents::make_brief(rig.p.path(), rig.schema, test::test_config(), rig.idx->snapshot(), {}, block, "", role);
    return b ? *b : "error: " + b.error().message;
  };
  // Who changes the cards is not told to leave them alone, and builds nothing.
  CHECK_FALSE_MESSAGE(base::contains(order("architect"), "Do not touch"), order("architect"));
  CHECK_FALSE(base::contains(order("architect"), "Build and test"));
  for (const char* role : {"worker", "tester", "checker", "finder", "designer"}) CHECK_MESSAGE(base::contains(order(role), "Do not touch: files of other blocks, the cards (block.ksl)"), role);
  // A role of the project that does not say what to give back.
  test::write(rig.p / ".karkas/roles/notes.md", "Read the names aloud.\n");
  test::write(rig.p / ".karkas/roles/more.md", "---\nbase: notes\nedits: none\n---\nTwice.\n");
  test::write(rig.p / ".karkas/roles/told.md", "Read.\nGive back: one word.\n");
  test::write(rig.p / ".karkas/roles/sound.md", "---\nbase: checker\n---\nPlay it.\n");
  CHECK(base::contains(order("notes"), "\nReport: "));
  CHECK(base::contains(order("more"), "\nReport: "));
  CHECK(base::contains(order("more", "dsp"), "\nReport: "));
  CHECK_FALSE(base::contains(order("told"), "\nReport: "));
  CHECK_FALSE(base::contains(order("sound"), "\nReport: "));
  // What it may change stands in its file: said where that is why it gets no order.
  CHECK(base::contains(order("notes", ""), "error: a notes works on one block: name it"));
  CHECK(base::contains(order("notes", ""), "\"edits: none\" or \"edits: cards\" in .karkas/roles/notes.md: it may have a group or the project"));
  CHECK_FALSE(base::contains(order("worker", ""), "edits:"));
}

TEST_CASE("brief: a block that has no tests yet says where they go") {
  const auto told = [](const std::string& lang, const std::string& file, const char* role) {
    test::TempDir d;
    test::write(d / "project.ksl", "@project p\nlang    " + lang + "\n");
    test::write(d / "blocks/money/block.ksl", "@block money\npurpose sums\nkind    leaf\nfn      total(items) -> int\ninv     a sum has no rest\n");
    test::write(d / file, "\n");
    const auto schema = project::load_schema(d.path());
    REQUIRE_MESSAGE(schema, (schema ? "" : schema.error().str()));
    auto idx = analysis::Index::open(d.path());
    REQUIRE(idx);
    REQUIRE((*idx)->update());
    const auto b = agents::make_brief(d.path(), *schema, test::test_config(), (*idx)->snapshot(), {}, "money", "", role);
    REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
    return *b;
  };
  CHECK_MESSAGE(base::contains(told("python", "blocks/money/money.py", "tester"), "\nIts tests go to blocks/money/tests/unit/\n"), told("python", "blocks/money/money.py", "tester"));
  CHECK(base::contains(told("cpp", "blocks/money/api/money.hpp", "worker"), "\nIts tests go to blocks/money/tests/contract/\n"));
  CHECK_FALSE(base::contains(told("python", "blocks/money/tests/unit/test_money.py", "tester"), "Its tests go to"));
  CHECK_FALSE(base::contains(told("python", "blocks/money/money.py", "finder"), "Its tests go to"));
}

TEST_CASE("brief: where the user's AI does the work the order of a block is that of the worker") {
  BriefRig rig;
  auto cfg = test::test_config();
  cfg.agents_mode = "tool";
  const auto b = agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp.chain", "x");
  REQUIRE(b);
  CHECK(*b == *agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp.chain", "x", "worker"));
}

TEST_CASE("brief: a role works on a group and on the project where it needs no block") {
  BriefRig rig;
  const auto order = [&](const char* role, const char* block, const char* task = "") {
    const auto b = agents::make_brief(rig.p.path(), rig.schema, test::test_config(), rig.idx->snapshot(), {}, block, task, role);
    return b ? *b : "error: " + b.error().message;
  };
  const auto f = order("finder", "", "the sound stops after a minute");
  INFO(f);
  CHECK(f.starts_with("# Brief for a subagent: finder — the project wavkit\n"));
  CHECK(base::contains(f, "Task: the sound stops after a minute"));
  CHECK(base::contains(f, "\n  dsp — "));
  CHECK_FALSE(base::contains(f, "\n  dsp.chain — "));  // one level: kk_view shows more
  CHECK(base::contains(f, "Project rules:"));
  const auto a = order("architect", "dsp");
  INFO(a);
  CHECK(a.starts_with("# Brief for a subagent: architect — group dsp\n"));
  CHECK(base::contains(a, "\n  dsp.chain — "));
  CHECK(base::contains(a, "\n  dsp.gain — "));
  // Code and tests belong to one block.
  CHECK(order("worker", "dsp").starts_with("error: dsp is a group: a worker works on one of its blocks (dsp."));
  CHECK(order("tester", "").starts_with("error: a tester works on one block: name it"));
}

TEST_CASE("brief: without a block and a role the roles there are") {
  BriefRig rig;
  test::write(rig.p / ".karkas/roles/sound.md", "---\nfor: listens to the result\nbase: checker\n---\nPlay it.\n");
  test::write(rig.p / ".karkas/roles/lost.md", "---\nbase: nobody\n---\nx\n");
  const auto b = agents::make_brief(rig.p.path(), rig.schema, test::test_config(), rig.idx->snapshot(), {}, "");
  REQUIRE(b);
  INFO(*b);
  for (const char* name : {"architect", "worker", "tester", "checker", "finder", "designer"}) CHECK_MESSAGE(base::contains(*b, fmt::format("\n  {} — ", name)), name);
  CHECK(base::contains(*b, "\n  sound — listens to the result (of this project, stands on checker: .karkas/roles/sound.md)\n"));
  CHECK(base::contains(*b, ".karkas/roles/lost.md: there is no role nobody to stand on"));
  CHECK(base::contains(*b, "kk_brief(role, block, task)"));
  CHECK(base::contains(*b, ".karkas/roles/<name>.md"));
}

TEST_CASE("brief: beside C++ a block in Python has its files in its folder, whoever uses it reads them there (T-0022)") {
  test::TempDir d("beside");
  test::write(d / "project.ksl", "@project two\nlang    cpp python\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  test::write(d / "blocks/draw/block.ksl", "@block draw\npurpose makes the pictures\nkind    leaf\nthread  any\nlang    python\nfn      make() -> void\ninv     a picture is never empty\n");
  test::write(d / "blocks/show/block.ksl", "@block show\npurpose shows them\nkind    leaf\nthread  any\nlang    python\nfn      show() -> void\ncall    draw:make\ninv     x\n");
  const auto told = [&](const char* block) {
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    auto i = analysis::Index::open(d.path());
    REQUIRE(i);
    REQUIRE((*i)->update());
    const auto b = agents::make_brief(d.path(), *s, test::test_config(), (*i)->snapshot(), {}, block);
    REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
    return *b;
  };
  auto b = told("draw");
  CHECK_MESSAGE(base::contains(b, "blocks/draw/ (not written yet), its tests in blocks/draw/tests/unit/"), b);
  CHECK_MESSAGE(base::contains(b, "kk_run_tests draw (the block's tests)"), b);
  test::write(d / "blocks/draw/draw.py", "def make():\n    return 1\n");
  b = told("draw");
  CHECK_MESSAGE(base::contains(b, "blocks/draw/draw.py"), b);
  b = told("show");
  CHECK_MESSAGE(base::contains(b, "draw [blocks/draw/draw.py]: make() -> void"), b);
  for (const char* w : {"api/", "impl/", "headers"}) CHECK_FALSE_MESSAGE(base::contains(b, w), w << "\n" << b);
}
