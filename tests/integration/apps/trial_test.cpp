// karkas trial from the announcement to the report, over the program itself (docs/adr/0095): each step rests on what the one
// before it closed. A shell script stands in for Claude Code; the translator's answer is written by hand.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/git_repo.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using base::contains;
using nlohmann::json;

#ifndef _WIN32  // the stand-in is a shell script (docs/adr/0046)
namespace {

struct Trial {
  Trial() {
    r.set("blocks/gain/api/gain.hpp", "#pragma once\nint gain(int x);\n");
    r.set("blocks/gain/impl/gain.cpp", "#include \"gain.hpp\"\nint gain(int x) { return x - 2; }\n");
    r.set("blocks/ring/api/ring.hpp", "#pragma once\nint ring_next(int at);\n");
    r.set("blocks/ring/impl/ring.cpp", "#include \"ring.hpp\"\nint ring_next(int at) { return at + 1; }\n");
    r.set("tests/gain.sh", "grep -q 'int gain' blocks/gain/impl/gain.cpp\n");
    base = r.commit("the first version");
    r.set("blocks/gain/impl/gain.cpp", "#include \"gain.hpp\"\nint gain(int x) { return x * 2; }\n");
    r.set("tests/gain.sh", "grep -q 'x \\* 2' blocks/gain/impl/gain.cpp || { echo wrong gain; exit 1; }\n");
    (void)r.commit("fix the loudness of quiet samples\n\nThey came out silent instead of twice as loud.");
    r.set("VERSION", "2\n");
    (void)r.commit("bump the version");
    r.set("blocks/ring/impl/ring.cpp", "#include \"ring.hpp\"\nint ring_next(int at) { return at + 1; }\nint ring_limit(int at) { return at > 7 ? 7 : at; }\n");
    r.set("tests/ring.sh", "grep -q ring_limit blocks/ring/impl/ring.cpp\n");
    last = r.commit("add a limiter that keeps the position in range");
    // K solves both, A none; whoever reads its answer hears nothing of the repository.
    test::write(d / "claude",
                "#!/bin/sh\n"
                "case \"$*\" in\n"
                "*--agent*limiter*|*limiter*--agent*) echo 'int ring_limit(int at) { return at > 7 ? 7 : at; }' >> blocks/ring/impl/ring.cpp ;;\n"
                "*--agent*) printf '#include \"gain.hpp\"\\nint gain(int x) { return x * 2; }\\n' > blocks/gain/impl/gain.cpp ;;\n"
                "esac\n"
                "echo '{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,\"result\":\"done\",\"total_cost_usd\":0.25,\"num_turns\":3,\"modelUsage\":{\"m\":{\"costUSD\":0.25,\"inputTokens\":100,"
                "\"outputTokens\":100,\"cacheReadInputTokens\":9800}}}'\n");
    std::filesystem::permissions(d / "claude", std::filesystem::perms::owner_all);
    test::write(d / "trial/karkas.toml", "[bench]\nclaude_command = \"" + (d / "claude").string() + "\"\n");
  }
  std::string karkas(const std::vector<std::string>& args, int code = 0) const {
    base::RunOptions o;
    o.argv = {KK_KARKAS};
    o.argv.insert(o.argv.end(), args.begin(), args.end());
    o.cwd = d / "trial";
    o.timeout = std::chrono::seconds(100);
    const auto x = base::run(o);
    REQUIRE(x);
    CAPTURE(base::join(args, " "));
    REQUIRE_MESSAGE(x->exit_code == code, x->output);
    return x->output;
  }
  std::string trial(std::vector<std::string> args, int code = 0) const {
    args.insert(args.begin(), "trial");
    return karkas(args, code);
  }
  [[nodiscard]] std::string file(const std::string& name) const { return test::read(d / ("trial/" + name)); }
  void set(const std::string& name, const std::string& text) const { test::write(d / ("trial/" + name), text); }
  void cards() const {
    set("base/project.ksl", "@project toy\nlang cpp\n");
    set("base/words.ksl", "@words toy\ntype data \"anything\"\ntype samples is=data \"numbers of a sound\"\ntype ring is=data \"a buffer read in a circle\"\n");
    set("base/blocks/gain/block.ksl", "@block gain\npurpose makes samples louder\nkind    leaf\nthread  any\nfn      gain(x) -> int\npart    loud gain\ngive    loud.G1 computes(samples) ev=gain\n");
    set("base/blocks/ring/block.ksl", "@block ring\npurpose steps through a ring\nkind    leaf\nthread  any\nfn      ring_next(at) -> int\npart    step ring_next\ngive    step.G1 keeps(ring) ev=ring_next\n");
  }

  test::GitRepo r{"trialsource"};
  test::TempDir d{"trialflow"};
  std::string base, last;
};

}  // namespace

TEST_CASE("trial: from the announcement to the report, each step after the one it rests on is closed") {
  const Trial t;
  CHECK(contains(t.trial({"state"}), "nothing is announced yet"));
  auto out = t.trial({"announce", "--name", "toy", "--repository", t.r.path().string(), "--base", t.base, "--last", t.last, "--check", "for t in tests/*.sh; do sh $t || exit 1; done", "--sides", "A,K"});
  CHECK(contains(out, "karkas trial freeze prereg"));
  CHECK(contains(t.trial({"base"}, 1), "prereg is not closed yet"));
  t.trial({"freeze", "prereg"});

  t.trial({"base"});
  CHECK(contains(t.trial({"cards"}, 1), "no project of Karkas yet"));
  t.cards();
  t.trial({"cards"});
  CHECK(contains(t.trial({"tasks"}, 1), "cards is not closed yet"));
  t.trial({"freeze", "cards"});

  out = t.trial({"tasks"});
  CHECK(contains(out, "2 tasks, 1 commits left out"));
  CHECK(contains(out, "fewer than the announced 24"));
  CHECK(contains(t.file("selection.md"), "bump the version"));
  CHECK(contains(t.trial({"tasks"}, 1), "tasks.json is there already"));
  CHECK(contains(t.trial({"check", "--work", (t.d / "work").string()}), "2 tasks have a check that proves something"));
  CHECK(contains(t.trial({"known", "--allow-usd", "0"}), "0 asked"));
  t.trial({"freeze", "selection"});
  const auto tasks = json::parse(t.file("tasks.json"))["tasks"];
  REQUIRE(tasks.size() == 2);
  CHECK(tasks[0]["truth"] == json::array({"gain"}));
  CHECK(tasks[1]["truth"] == json::array({"ring"}));

  CHECK(contains(t.trial({"search"}, 1), "formulas is not closed yet"));
  t.set("formulas.json", R"js({"schema": "karkas.spec.questions/1", "usd": 0.01, "tokens": 2000, "questions": [
    {"id": "t01", "text": "x", "formula": "repair: computes(samples)", "truth": ["gain"]}, {"id": "t02", "text": "y", "formula": "add: keeps(ring)", "truth": ["ring"]}]})js");
  t.trial({"freeze", "formulas"});
  t.trial({"search"});
  CHECK(contains(t.trial({"estimate"}), "12 runs to do, 0 done already\nat most $60.00"));

  const std::vector<std::string> run = {"run", "--reps", "1", "--work", (t.d / "work").string(), "--allow-usd"};
  auto with = [&](const char* sum) {
    auto args = run;
    args.emplace_back(sum);
    return args;
  };
  CHECK(contains(t.trial(with("0")), "0 runs, $0.00\n4 left: $0.00 of the allowed $0.00 are spent"));
  CHECK(contains(t.trial(with("100")), "4 runs, $1.00\n"));
  CHECK(contains(t.trial({"estimate", "--reps", "1"}), "0 runs to do, 4 done already"));

  out = t.trial({"report"});
  CHECK(contains(out, "reached  among the first three: 100 % (2 of 2"));
  CHECK(contains(out, "?        the cause of a bug first, after reading: not measured"));
  const auto report = t.file("REPORT.md");
  CHECK(contains(report, "| A | 2 | 2 | 0 % |"));
  CHECK(contains(report, "| K | 2 | 2 | 100 % |"));
  CHECK(contains(report, "2 tasks instead of the announced 24"));

  // What was closed stays: a change stops the runs until its reason is written down.
  t.set("tasks.json", base::replace_all(t.file("tasks.json"), "silent", "too silent"));
  CHECK(contains(t.trial(with("100"), 1), "changed after it was announced: tasks.json: changed"));
  t.trial({"deviate", "selection", "the text said it wrongly"});
  CHECK(contains(t.trial(with("100")), "0 runs"));
  CHECK(contains(t.trial({"report"}), "written"));
  CHECK(contains(t.file("REPORT.md"), "the text said it wrongly"));
}

TEST_CASE("trial: the server of a side offers the search and nothing that shows code") {
  const Trial t;
  t.cards();
  test::write(t.d / "ask", std::string(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})") + "\n");
  base::RunOptions o;
  o.cwd = t.d.path();
  o.timeout = std::chrono::seconds(60);
  auto tools = [&](const std::string& list) {
    o.argv = base::shell_argv(std::string("'") + KK_KARKAS + "' mcp --project trial/base --tools " + list + " < ask");
    const auto x = base::run(o);
    REQUIRE(x);
    return *x;
  };
  const auto two = tools("kk_spec_search,kk_neighbors");
  CHECK(two.ok());
  CHECK(contains(two.output, "\"kk_spec_search\""));
  CHECK(contains(two.output, "\"kk_neighbors\""));
  CHECK_FALSE(contains(two.output, "\"kk_code\""));
  const auto none = tools("kk_spec_serch");
  CHECK_FALSE(none.ok());
  CHECK(contains(none.output, "this project offers no tool kk_spec_serch"));
}
#endif
