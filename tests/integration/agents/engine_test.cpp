#include <doctest/doctest.h>

#include "kk/agents/engine.hpp"
#include "kk/agents/router.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/changes.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"
#include "kk/project/now.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/indexed.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

struct Rig {
  test::FixtureCopy p{"wavkit"};
  test::ScriptedModel model;
  test::FakeTests tests;
  std::unique_ptr<agents::Engine> engine;
  explicit Rig(bool fake_tests = true, project::Config cfg = test::test_config()) {
    agents::EngineOptions o;
    o.providers = model.factory();
    if (fake_tests) o.tests = &tests;
    auto e = agents::Engine::create(p.path(), cfg, o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
  }
  std::string ticket_text(const std::string& id) { return test::read(p / ".karkas/tickets" / (id + ".ksl")); }
};

json dispatch(const std::string& block, const std::string& difficulty, const std::string& why) {
  return {{"block", block}, {"difficulty", difficulty}, {"why", why}};
}

build::TestRun failing() {
  build::TestRun r;
  r.build_ok = true;
  r.ok = false;
  r.text = "tests stream.ring contract 2/3\nfail contract: never loses or duplicates frames\n";
  return r;
}

}  // namespace

TEST_CASE("engine: a bug descends the schema to the leaf and is fixed (13.3, 10.2)") {
  Rig rig;
  rig.model.tool("dispatch", {{"block", "stream"}, {"suspect", {"stream", "dsp"}}, {"difficulty", "M"},
                              {"why", "frames dropped before dsp; ring runs empty"}});
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"suspect", {"stream.ring", "stream.pump"}},
                              {"ruled_out", {"stream.pump"}}, {"difficulty", "M"}, {"why", "drops at wraparound"}});
  rig.model.tool("read_file", {{"path", "impl/ring.cpp"}});
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "off-by-one at wraparound"}, {"fix", "mask index with cap-1"},
                            {"files", {"impl/ring.cpp"}}, {"api", "unchanged"}});
  auto r = rig.engine->debug("crackle in output after ~10 s of playback", {"contract stream.ring/no_drop FAIL"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "L0 orchestrator at=root suspect=stream,dsp pick=stream difficulty=M"));
  CHECK(base::contains(t, "L1 navigator    at=stream suspect=stream.ring,stream.pump ruled_out=stream.pump pick=stream.ring"));
  CHECK(base::contains(t, "L2 worker       at=stream.ring model=medium attempt=1 outcome=fixed"));
  CHECK(base::contains(t, "cause   off-by-one at wraparound"));
  CHECK(base::contains(t, "api     unchanged"));
  CHECK(base::contains(t, "verify"));
  // The program writes the history line of the leaf (3.10).
  CHECK(base::contains(test::read(rig.p / "blocks/stream/ring/block.ksl"), "hist    T-0001 off-by-one at wraparound -> mask index"));
  // Tiers: strong orchestrator, medium navigator, routed worker (est M + thread crossing + difficulty M = 4).
  REQUIRE(rig.model.calls.size() == 4);
  CHECK(rig.model.calls[0].tier == "strong");
  CHECK(rig.model.calls[1].tier == "medium");
  CHECK(rig.model.calls[2].tier == "medium");
  // Nobody above the leaf ever receives code (13.3).
  for (int i = 0; i < 2; ++i) {
    auto text = test::ScriptedModel::request_text(rig.model.calls[static_cast<std::size_t>(i)].req);
    CHECK_FALSE(base::contains(text, "#include"));
    CHECK_FALSE(base::contains(text, "std::atomic"));
  }
  auto worker_text = test::ScriptedModel::request_text(rig.model.calls[2].req);
  CHECK(base::contains(worker_text, "std::atomic"));
  // The worker gets the path view: the L0 suspect dsp (another branch) is not in it (app. D).
  CHECK(base::contains(worker_text, "@ticket T-0001 view=path at=stream.ring"));
  CHECK_FALSE(base::contains(worker_text, "suspect=stream,dsp"));
  // Runs reach the index from the journals.
  CHECK(test::open_index(rig.p.path())->runs().size() == 3);
}

TEST_CASE("engine: failing tests escalate the worker cheap -> medium -> strong -> human (11.3)") {
  Rig rig;
  rig.tests.fn = [](const std::vector<std::string>&) { return failing(); };
  rig.model.tool("dispatch", dispatch("stream", "S", "frames dropped"));
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring drops"));
  for (int i = 0; i < 6; ++i) rig.model.tool("report", {{"status", "fixed"}, {"cause", "maybe"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  escalated"));
  std::vector<std::string> tiers;
  for (std::size_t i = 2; i < rig.model.calls.size(); ++i) tiers.push_back(rig.model.calls[i].tier);
  CHECK(tiers == std::vector<std::string>{"cheap", "cheap", "medium", "medium", "strong", "strong"});
  CHECK(base::contains(t, "attempt=6 outcome=failed"));
  // The next model gets a summary of the previous attempts.
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[4].req), "previous attempts"));
}

TEST_CASE("engine: not_here sends the ticket back to the navigator, which picks another child") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "frames dropped before dsp"));
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring suspected"));
  rig.model.tool("report", {{"status", "not_here"}, {"cause", "ring keeps every frame; pump pushes short chunks"}});
  rig.model.tool("dispatch", {{"block", "stream.pump"}, {"ruled_out", {"stream.ring"}}, {"difficulty", "S"}, {"why", "ring ruled out"}});
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "partial push ignored"}, {"fix", "retry until accepted"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "at=stream.ring model=cheap attempt=1 outcome=not_here"));
  CHECK(base::contains(t, "fact    stream.ring not_here: ring keeps every frame; pump pushes short chunks"));
  CHECK(base::contains(t, "ruled_out=stream.ring pick=stream.pump"));
}

TEST_CASE("engine: needs_contract_change becomes a pending @change and the ticket waits for a human") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "consumer needs to drain the ring"},
                            {"api", "change_requested"}, {"proposal", "~ @block stream.ring\n+ fn reset() -> void"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  CHECK(base::contains(rig.ticket_text("T-0001"), "status  escalated"));
  edit::ChangeStore changes(rig.p.path());
  auto c = changes.load("C-0001");
  REQUIRE(c);
  CHECK(c->status.value == "pending");
  CHECK(c->from.value == "worker T-0001");
  REQUIRE(c->diff.size() == 2);
  CHECK(c->diff[1].text == "fn reset() -> void");
  // Approval applies the diff, unfreezes nothing (not frozen) and notes the ticket.
  auto a = rig.engine->approve("C-0001");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(base::contains(test::read(rig.p / "blocks/stream/ring/block.ksl"), "fn      reset() -> void"));
  CHECK(base::contains(rig.ticket_text("T-0001"), "note    C-0001 approved"));
}

TEST_CASE("engine: a worker's proposal may change a neighbour's card too: one @change for both blocks (bugs.txt 2)") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "the pump must drain the ring before a restart"},
                            {"api", "change_requested"},
                            {"proposal", "~ @block stream.ring\n+ fn reset() -> void\n~ @block stream.pump\n+ call stream.ring:reset"}});
  auto r = rig.engine->debug("crackle after a restart", {});
  REQUIRE(r);
  edit::ChangeStore changes(rig.p.path());
  auto c = changes.load("C-0001");
  REQUIRE(c);
  REQUIRE(c->diff.size() == 4);
  auto a = rig.engine->approve("C-0001");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(base::contains(test::read(rig.p / "blocks/stream/ring/block.ksl"), "fn      reset() -> void"));
  CHECK(base::contains(test::read(rig.p / "blocks/stream/pump/block.ksl"), "call    stream.ring:reset"));
}

TEST_CASE("engine: a code diff of api/ as proposal is refused by report and the worker corrects it in the same run") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  // First a unified diff of api/ instead of a KSL card diff: report refuses it (not terminal).
  rig.model.tool("report", {{"status", "needs_contract_change"},
                            {"cause", "api/ring.hpp does not declare reset() though the card does"},
                            {"api", "change_requested"},
                            {"proposal", "--- api/ring.hpp\n+++ api/ring.hpp\n void push();\n+void reset();"}});
  // Then, as the error says, no proposal and the missing declaration in cause and fix.
  rig.model.tool("report", {{"status", "needs_contract_change"},
                            {"cause", "api/ring.hpp does not declare reset() though the card does"},
                            {"fix", "Add void reset(); to api/ring.hpp"},
                            {"api", "change_requested"}});
  // Up to the orchestrator (11.3), which sees the worker's cause and gives the ticket to the human.
  rig.model.tool("escalate", {{"note", "add void reset(); to api/ring.hpp, then karkas approve api stream.ring"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);  // orchestrator, navigator, two worker steps, orchestrator
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[3].req), "proposal cannot become a @change"));
  auto orch = test::ScriptedModel::request_text(rig.model.calls[4].req);
  CHECK(rig.model.calls[4].tier == "strong");
  CHECK(base::contains(orch, "Add void reset(); to api/ring.hpp"));
  CHECK(base::contains(orch, "stream.ring: needs_contract_change"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  escalated"));
  CHECK(base::contains(t, "attempt=1 outcome=needs_contract_change"));
  CHECK(base::contains(t, "L0 orchestrator at=root outcome=escalated"));
  CHECK(base::contains(t, "note    add void reset(); to api/ring.hpp, then karkas approve api stream.ring"));
  // No @change is left behind.
  edit::ChangeStore changes(rig.p.path());
  auto cs = changes.list();
  REQUIRE(cs);
  CHECK(cs->empty());
}

TEST_CASE("engine: a KSL proposal that changes no card is refused by report and the worker corrects it in the same run") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  // Parses as KSL, but only selects a block: report refuses it (not terminal).
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "ring needs reset"},
                            {"api", "change_requested"}, {"proposal", "~ @block stream.ring"}});
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "ring needs reset"},
                            {"api", "change_requested"}, {"proposal", "~ @block stream.ring\n+ fn reset() -> void"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 4);
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[3].req), "the diff changes no card"));
  edit::ChangeStore changes(rig.p.path());
  auto cs = changes.list();
  REQUIRE(cs);
  CHECK(cs->size() == 1);
}

TEST_CASE("engine: '~' before a card line is refused by report with the syntax of a line change") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "ring needs reset"},
                            {"api", "change_requested"}, {"proposal", "~ @block stream.ring\n~ purpose a ring\n+ fn reset() -> void"}});
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "ring needs reset"},
                            {"api", "change_requested"}, {"proposal", "~ @block stream.ring\n+ fn reset() -> void"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 4);
  auto err = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(err, "'~' selects a record"));
  CHECK(base::contains(err, "'- old line' then '+ new line'"));
  edit::ChangeStore changes(rig.p.path());
  auto cs = changes.list();
  REQUIRE(cs);
  CHECK(cs->size() == 1);
}

TEST_CASE("engine: needs_contract_change with no proposal goes up to the orchestrator, which cannot send it back") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "the card is right but api/ is stale"},
                            {"fix", "Add void reset(); to api/ring.hpp"}, {"api", "change_requested"}});
  // The orchestrator tries the same leaf again: refused in this run (the leaf already answered).
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "implement reset"));
  rig.model.tool("escalate", {{"note", "api/ring.hpp lacks reset(); add it and approve the api"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);
  auto refused = test::ScriptedModel::request_text(rig.model.calls[4].req);
  CHECK(base::contains(refused, "stream.ring already answered in this run (needs_contract_change"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  escalated"));
  CHECK(base::contains(t, "fact    stream.ring needs_contract_change: the card is right but api/ is stale; Add void reset();"));
  CHECK(base::contains(t, "api/ring.hpp lacks reset(); add it and approve the api"));
  CHECK(base::contains(t, "state   "));
  edit::ChangeStore changes(rig.p.path());
  auto cs = changes.list();
  REQUIRE(cs);
  CHECK(cs->empty());
  // Running the ticket again with nothing changed starts no model (ADR 0020)...
  auto calls = rig.model.calls.size();
  auto again = rig.engine->run_ticket("T-0001");
  REQUIRE_FALSE(again);
  CHECK(base::contains(again.error().message, "nothing changed since"));
  CHECK(base::contains(again.error().message, "--force"));
  CHECK(rig.model.calls.size() == calls);
  // ...a human change of the api/ unblocks it.
  auto api = rig.p / "blocks/stream/ring/api/ring.hpp";
  test::write(api, test::read(api) + "\n// reset() added by the human\n");
  rig.model.tool("close", {{"verdict", "done"}, {"note", "api updated by the human"}});
  auto after = rig.engine->run_ticket("T-0001");
  REQUIRE_MESSAGE(after, (after ? "" : after.error().str()));
  CHECK(rig.model.calls.size() == calls + 1);
  // The orchestrator is told that the project changed since the last result.
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls.back().req), "changed since the last result"));
}

TEST_CASE("engine: a ticket that stopped on a human runs again once the AI is another one (ADR 0081)") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "the card is right but api/ is stale"},
                            {"fix", "Add void reset(); to api/ring.hpp"}, {"api", "change_requested"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "implement reset"));
  rig.model.tool("escalate", {{"note", "api/ring.hpp lacks reset(); add it and approve the api"}});
  REQUIRE(rig.engine->debug("crackle", {}));
  REQUIRE(base::contains(rig.ticket_text("T-0001"), "status  escalated"));
  // The same AI: refused, nothing changed.
  auto same = rig.engine->run_ticket("T-0001");
  REQUIRE_FALSE(same);
  CHECK(base::contains(same.error().message, "nothing changed since"));
  // The human connects another AI: the orchestrator's model is another one now, the ticket may run with it.
  auto cfg = test::test_config();
  cfg.roles["orchestrator"] = "medium";
  agents::EngineOptions o;
  o.providers = rig.model.factory();
  o.tests = &rig.tests;
  auto other = agents::Engine::create(rig.p.path(), cfg, o);
  REQUIRE(other);
  const auto calls = rig.model.calls.size();
  rig.model.tool("close", {{"verdict", "done"}, {"note", "the other AI looked again"}});
  auto after = (*other)->run_ticket("T-0001");
  REQUIRE_MESSAGE(after, (after ? "" : after.error().str()));
  CHECK(rig.model.calls.size() == calls + 1);
  CHECK(rig.model.calls.back().tier == "medium");
}

TEST_CASE("engine: models pinned per level and per block override the roles (ADR 0011)") {
  auto cfg = test::test_config();
  cfg.levels = {{0, "medium"}, {2, "strong"}};
  cfg.block_tiers = {{"stream.ring", "cheap"}};
  Rig rig(true, cfg);
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("ask", {{"block", "stream.pump"}, {"question", "rate?"}});
  rig.model.tool("answer", {{"text", "48k"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "L", "ring"));
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "c"}, {"fix", "f"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() >= 5);
  CHECK(rig.model.calls[0].tier == "medium");  // orchestrator: level 0
  CHECK(rig.model.calls[1].tier == "medium");  // navigator of stream: level 1 not pinned, role tier
  CHECK(rig.model.calls[2].tier == "strong");  // ask stream.pump: level 2
  CHECK(rig.model.calls[4].tier == "cheap");   // worker stream.ring: its block beats level 2 and routing (L)
  CHECK(base::contains(rig.ticket_text("T-0001"), "model=cheap"));
}

TEST_CASE("engine: ask() runs a short agent of the child and appends only its answer (10.5)") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "x"));
  rig.model.tool("ask", {{"block", "stream.pump"}, {"question", "at what rate does the pump push?"}});
  rig.model.tool("answer", {{"text", "chunks of 256 frames, about 48k frames/s"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "pump rate ok"));
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "c"}, {"fix", "f"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "answer  at=stream.pump \"chunks of 256 frames, about 48k frames/s\""));
  CHECK(rig.model.calls[2].tier == "cheap");
  // The navigator gets the answer as the tool result, not the pump's context.
  auto nav = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK_FALSE(base::contains(nav, "#include"));
}

TEST_CASE("engine: the tester writes contract tests without reading impl/ (stage 6)") {
  Rig rig;
  rig.model.tool("read_file", {{"path", "impl/ring.cpp"}});
  rig.model.tool("write_file", {{"path", "tests/contract/extra_contract.cpp"},
                                {"content", "#include <doctest/doctest.h>\n#include \"ring.hpp\"\nTEST_CASE(\"x\") {}\n"}});
  rig.model.tool("report", {{"status", "done"}, {"tests", "3 invariants covered"}});
  auto r = rig.engine->run_tester("stream.ring");
  CHECK(r.status == "done");
  CHECK(std::filesystem::exists(rig.p / "blocks/stream/ring/tests/contract/extra_contract.cpp"));
  for (const auto& path : r.reads) CHECK_FALSE(base::contains(path, "impl/"));
  // The attempt to read impl/ was answered with an error.
  const auto& second = rig.model.calls[1].req;
  const auto& results = second.messages.back().content;
  REQUIRE_FALSE(results.empty());
  CHECK(results.back().is_error);
  CHECK(base::contains(results.back().text, "impl/ is not readable"));
  // And its context has no implementation either.
  CHECK_FALSE(base::contains(test::ScriptedModel::request_text(rig.model.calls[0].req), "std::atomic"));
}

TEST_CASE("engine: design top-down with stops for approval (13.1)") {
  test::TempDir d{"design"};
  test::write(d / "project.ksl", "@project calc\nlang    cpp\nstd     c++20\ntest    doctest\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(d.path(), test::test_config(), o);
  REQUIRE(e);
  auto& engine = **e;
  model.tool("write_card", {{"block", "app"}, {"ksl", "@block app\npurpose command line\nkind    entry\nthread  main\n"}});
  model.tool("write_card", {{"block", "core"}, {"ksl", "@block core\npurpose arithmetic on numbers\nkind    group\n"}});
  model.tool("write_card", {{"block", "core.calc"}, {"ksl", "@block core.calc\npurpose x\nkind    leaf\n"}});  // outside scope
  model.tool("report", {{"status", "done"}, {"summary", "two blocks"}});
  auto r = engine.design("calculator on the command line");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(*r, "app   entry  command line"));
  CHECK(base::contains(*r, "STOP"));
  CHECK_FALSE(std::filesystem::exists(d / "blocks/core/calc/block.ksl"));
  CHECK(base::contains(test::read(d / "project.ksl"), "idea    calculator on the command line"));
  REQUIRE(engine.approve("L0"));

  model.tool("write_card", {{"block", "core.calc"},
                            {"ksl", "@block core.calc\npurpose add two integers\nkind    leaf\nthread  main\nest     S\n"
                                    "fn      add(int, int) -> int\ninv     add is commutative\n"}});
  model.tool("write_api", {{"block", "core.calc"}, {"file", "calc.hpp"},
                           {"code", "#pragma once\nstruct ICalc { virtual ~ICalc() = default; virtual int add(int a, int b) = 0; };\n"}});
  model.tool("write_api", {{"block", "core.calc"}, {"file", "../evil.hpp"}, {"code", "x"}});
  model.tool("report", {{"status", "done"}});
  auto x = engine.expand("core", false);
  REQUIRE_MESSAGE(x, (x ? "" : x.error().str()));
  CHECK(std::filesystem::exists(d / "blocks/core/calc/api/calc.hpp"));
  CHECK_FALSE(std::filesystem::exists(d / "blocks/core/evil.hpp"));
  auto a = engine.approve("api");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(base::contains(*a, "api frozen for 1 blocks"));
  CHECK(std::filesystem::exists(d / "CMakeLists.txt"));
  CHECK(std::filesystem::exists(d / "blocks/core/calc/impl/calc.cpp"));
  CHECK(base::contains(test::read(d / ".karkas/approvals.json"), "core.calc"));
  // The frozen api cannot be rewritten by the architect.
  model.tool("write_api", {{"block", "core.calc"}, {"file", "calc.hpp"}, {"code", "changed"}});
  model.tool("report", {{"status", "done"}});
  REQUIRE(engine.expand("core.calc", false));
  CHECK_FALSE(base::contains(test::read(d / "blocks/core/calc/api/calc.hpp"), "changed"));
}

TEST_CASE("engine: a card with a line its kind does not allow is refused at once, so the architect fixes it in its run") {
  // Test_game: the architect gave the entry block fn and inv lines and the shared block an est; write_card took them,
  // the design ended with 6 errors (E08) and every ticket was blocked by them.
  test::TempDir d{"design_e08"};
  test::write(d / "project.ksl", "@project calc\nlang    cpp\nstd     c++20\ntest    doctest\n");
  test::ScriptedModel model;
  agents::EngineOptions o;
  o.providers = model.factory();
  auto e = agents::Engine::create(d.path(), test::test_config(), o);
  REQUIRE(e);
  model.tool("write_card", {{"block", "app"},
                            {"ksl", "@block app\npurpose command line\nkind    entry\nthread  main\nfn      main() -> int\n"
                                    "inv     main returns 0 on success\n"}});
  model.tool("write_card", {{"block", "app"}, {"ksl", "@block app\npurpose command line\nkind    entry\nthread  main\n"
                                                      "note    main returns 0 on success\n"}});
  model.tool("report", {{"status", "done"}, {"summary", "one block"}});
  auto r = (*e)->design("calculator on the command line");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto& results = model.calls[1].req.messages.back().content;
  REQUIRE_FALSE(results.empty());
  CHECK(results.back().is_error);
  CHECK_MESSAGE(base::contains(results.back().text, "'fn' is not allowed in a entry block"), results.back().text);
  CHECK(base::contains(results.back().text, "'inv' is not allowed in a entry block"));
  CHECK(base::contains(results.back().text, "nothing written"));
  CHECK(base::contains(results.back().text, "An entry block takes only: purpose, kind, thread, est, lang, files, in, out, call, use, note, hist."));
  CHECK_FALSE(base::contains(*r, "E08"));
  CHECK(base::contains(test::read(d / "blocks/app/block.ksl"), "note    main returns 0 on success"));
}

TEST_CASE("engine: real build - the ring wraparound bug is found by descent and fixed (stage 6/7 acceptance)") {
  Rig rig(false);
  auto ring = rig.p / "blocks/stream/ring/impl/ring.cpp";
  auto text = test::read(ring);
  REQUIRE(base::contains(text, "buf_[(head + i) & mask_] = frames[i];"));
  test::write(ring, base::replace_all(text, "buf_[(head + i) & mask_] = frames[i];", "buf_[(head + i) % (buf_.size() - 1)] = frames[i];"));
  rig.model.tool("dispatch", dispatch("stream", "M", "frames lost before dsp"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "drops at wraparound"));
  rig.model.tool("test", json::object());
  rig.model.tool("edit_file", {{"path", "impl/ring.cpp"},
                               {"old", "buf_[(head + i) % (buf_.size() - 1)] = frames[i];"},
                               {"new", "buf_[(head + i) & mask_] = frames[i];"}});
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "write index wrapped at capacity-1"}, {"fix", "mask the index with cap-1"}});
  // Another agent tries to break the repair with a test of its own, which is built and run with the others (ADR 0100).
  const std::string attack = "blocks/stream/ring/tests/unit/attack.cpp";
  rig.model.tool("write_file", {{"path", attack},
                                {"content", R"(#include <doctest/doctest.h>

#include <random>
#include <vector>

#include "ring.hpp"

TEST_CASE("random pushes and pops keep every frame in order") {
  std::mt19937 rng(7);
  for (std::size_t cap = 1; cap <= 512; cap *= 2) {
    auto ring = wk::make_ring(cap);
    int in = 0, out = 0;
    for (int step = 0; step < 300; ++step) {
      std::vector<wk::Frame> some(rng() % (cap + 1)), got(rng() % (cap + 1));
      for (auto& f : some) f.left = static_cast<float>(in++);
      if (!ring->push(some)) in -= static_cast<int>(some.size());
      const auto n = ring->pop(got);
      for (std::size_t i = 0; i < n; ++i) REQUIRE(got[i].left == static_cast<float>(out++));
    }
  }
}
)"}});
  rig.model.tool("test", json::object());
  rig.model.tool("report", {{"status", "done"}, {"fix", "300 random steps at every size from 1 to 512"}, {"files", {attack}}});
  auto r = rig.engine->debug("crackle in output", {"contract stream.ring FAIL"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket_text("T-0001");
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "tried to break the repair and could not, with " + attack + ": 300 random steps"), t);
  REQUIRE(rig.model.calls.size() == 8);
  const auto tried = test::ScriptedModel::request_text(rig.model.calls[7].req);
  CHECK_MESSAGE(base::contains(tried, "tests stream.ring contract 3/3 unit 2/2"), tried);
  // The worker saw the failing contract test before fixing it.
  auto after_test = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(after_test, "never loses or duplicates frames"));
  auto snap = test::open_index(rig.p.path())->snapshot();
  CHECK(snap.block("stream.ring")->status == "passing");
}

TEST_CASE("engine: approving the api confirms blocks marked needs_review, also the entry without an api") {
  Rig rig;
  project::StateStore store(rig.p.path());
  REQUIRE(store.mark_review("app", "contract of stream.ring changed"));
  REQUIRE(store.mark_review("stream.pump", "contract of stream.ring changed"));
  auto r = rig.engine->approve("api");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto st = store.load();
  REQUIRE(st);
  CHECK_FALSE(st->review.contains("app"));
  CHECK_FALSE(st->review.contains("stream.pump"));
}

TEST_CASE("engine: approve api in a project with its own CMakeLists.txt freezes and generates no build (ADR 0016)") {
  Rig rig;
  const std::string own = "cmake_minimum_required(VERSION 3.20)\nproject(wavkit CXX)\n# the project's own build\n";
  test::write(rig.p / "CMakeLists.txt", own);
  auto r = rig.engine->approve("api");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(*r, "api frozen for"));
  CHECK(base::contains(*r, "own CMakeLists.txt"));
  CHECK(test::read(rig.p / "CMakeLists.txt") == own);
}

TEST_CASE("engine: a worker stopped by the user ends the descent, the ticket stays open, nothing escalates (ADR 0019)") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "frames dropped"));
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "ring drops"));
  // While the worker reads a file, the user presses "Stop" on it in the GUI.
  rig.model.then([&](const models::Request&) {
    for (const auto& a : models::active_runs(rig.p.path())) {
      if (a.role == "worker") REQUIRE(models::request_stop(rig.p.path(), a.journal));
    }
    return test::tool_response("read_file", {{"path", "impl/ring.cpp"}});
  });
  for (int i = 0; i < 6; ++i) rig.model.tool("report", {{"status", "fixed"}, {"cause", "never reached"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK(base::contains(r.error().message, "karkas ticket run T-0001"));
  CHECK(rig.model.calls.size() == 3);  // no second attempt, no stronger tier
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  open"));
  CHECK(base::contains(t, "at=stream.ring model=medium attempt=1 outcome=cancelled"));
  CHECK(base::contains(t, "stopped by the user at stream.ring (worker)"));
  CHECK(models::active_runs(rig.p.path()).empty());
  bool journal_says_cancelled = false;
  const auto runs = test::open_index(rig.p.path())->runs();
  for (const auto& run : runs) journal_says_cancelled |= run.role == "worker" && run.outcome == "cancelled";
  CHECK(journal_says_cancelled);
}

TEST_CASE("engine: SIGINT of the command stops the navigator and the descent (ADR 0019)") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "frames dropped"));
  rig.model.then([&](const models::Request&) {
    base::request_cancel();  // what the CLI's signal handler does
    return test::tool_response("view", {{"block", "stream"}});
  });
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "never reached"));
  auto r = rig.engine->debug("crackle", {});
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK(rig.model.calls.size() == 2);
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  open"));
  CHECK(base::contains(t, "stopped by the user at stream (navigator)"));
}

// --- ADR 0020: reasonable talk between the agents, no circles ---------------------------------

TEST_CASE("engine: a feature over two leaves comes back to the orchestrator after each done leaf") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring part"));  // a known leaf: no navigator hop
  rig.model.tool("report", {{"status", "done"}, {"fix", "ring gains reset"}, {"files", {"impl/ring.cpp"}}});
  rig.model.tool("dispatch", dispatch("stream.pump", "S", "pump part"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "pump calls reset on stop"}});
  rig.model.tool("close", {{"verdict", "done"}, {"note", "both parts in place"}});
  auto r = rig.engine->task("reset the stream on stop");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);
  auto second = test::ScriptedModel::request_text(rig.model.calls[2].req);
  CHECK(base::contains(second, "Finished in this run: stream.ring"));
  CHECK(base::contains(second, "stream.ring: done: ring gains reset"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "status  done\nfix     stream.ring: ring gains reset\nfiles   stream.ring: impl/ring.cpp"));
  CHECK(base::contains(t, "fix     stream.pump: pump calls reset on stop"));
  CHECK(base::contains(t, "note    both parts in place"));
}

TEST_CASE("engine: a done leaf of a feature is not sent the ticket again in the same run") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring part"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "ring gains reset"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring again"));
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("reset the stream on stop");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 4);
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[3].req), "stream.ring already answered in this run (done"));
}

TEST_CASE("engine: a cause in a contract test goes to the tester (needs_tester), who corrects it") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "contract test flakes"));
  rig.model.tool("report", {{"status", "needs_tester"}, {"cause", "the contract test samples fill before the last push"},
                            {"fix", "sample fill after the last push"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "the test samples fill after the last push"},
                            {"files", {"tests/contract/ring_contract.cpp"}}});
  auto r = rig.engine->debug("ring contract test flakes", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 3);
  CHECK(rig.model.calls[2].tier == "cheap");  // the tester's tier of [roles]
  auto tester = test::ScriptedModel::request_text(rig.model.calls[2].req);
  CHECK(base::contains(tester, "You are the TESTER"));
  CHECK(base::contains(tester, "the contract test samples fill before the last push"));
  CHECK(base::contains(tester, "Never weaken or drop an invariant"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "outcome=needs_tester"));
  CHECK(base::contains(t, "L2 tester       at=stream.ring model=cheap attempt=1 outcome=done"));
  CHECK(base::contains(t, "status  fixed"));
  CHECK(base::contains(t, "files   tests/contract/ring_contract.cpp"));
}

TEST_CASE("engine: in a feature, a leaf done after its tester fixed a contract test goes back to the orchestrator") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring part"));
  rig.model.tool("report", {{"status", "needs_tester"}, {"cause", "reset is in place; the contract test assumes no reset"},
                            {"fix", "let the test reset the ring first"}, {"files", {"impl/ring.cpp"}}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "the test resets the ring first"}, {"files", {"tests/contract/ring_contract.cpp"}}});
  rig.model.tool("dispatch", dispatch("stream.pump", "S", "pump part"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "pump calls reset on stop"}});
  rig.model.tool("close", {{"verdict", "done"}, {"note", "both parts in place"}});
  auto r = rig.engine->task("reset the stream on stop");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 6);  // flappy T-0014 closed after the tester, its second block undone
  auto orch = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(orch, "stream.ring: done (after the tester fixed a contract test)"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "fix     stream.ring: the test resets the ring first"));
  CHECK(base::contains(t, "files   stream.ring: impl/ring.cpp, tests/contract/ring_contract.cpp"));
  CHECK(base::contains(t, "fix     stream.pump: pump calls reset on stop"));
}

TEST_CASE("engine: schema errors that block a ticket are named, not left to a terminal") {
  // karkas-gui showed "schema errors (E) block the agents; run karkas check": its user has no terminal to run it in.
  Rig rig;
  REQUIRE(rig.engine->approve("L0"));  // before the approval the architect corrects them (ADR 0086)
  rig.model.tool("close", {{"verdict", "done"}, {"note", "nothing to do"}});
  REQUIRE(rig.engine->task("tidy the ring"));
  auto card = rig.p / "blocks/app/block.ksl";
  test::write(card, test::read(card) + "inv     main returns 0 on success\n");
  auto r = rig.engine->run_ticket("T-0001", true);
  REQUIRE_FALSE(r);
  CHECK_MESSAGE(base::contains(r.error().message, "E08 app: 'inv' is not allowed in a entry block"), r.error().message);
  CHECK(base::contains(r.error().message, "blocks/app/block.ksl:"));
  CHECK(rig.model.calls.size() == 1);
}

TEST_CASE("engine: a closed ticket runs again only with force, which reopens it") {
  Rig rig;
  rig.model.tool("close", {{"verdict", "done"}, {"note", "nothing to do"}});
  REQUIRE(rig.engine->task("tidy the ring"));
  auto again = rig.engine->run_ticket("T-0001");
  REQUIRE(again);
  CHECK(base::contains(*again, "is closed (karkas ticket run T-0001 --force reopens it)"));
  CHECK(rig.model.calls.size() == 1);
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "the part left undone"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "ring tidied"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto forced = rig.engine->run_ticket("T-0001", true);
  REQUIRE_MESSAGE(forced, (forced ? "" : forced.error().str()));
  CHECK(rig.model.calls.size() == 4);
  CHECK(base::contains(rig.ticket_text("T-0001"), "fix     stream.ring: ring tidied"));
}

TEST_CASE("engine: a navigator cannot send the ticket back to a child that just said not_here") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream", "M", "frames dropped"));
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring suspected"));
  rig.model.tool("report", {{"status", "not_here"}, {"cause", "the flaw is in the pump"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring again"));  // refused
  rig.model.tool("dispatch", dispatch("stream.pump", "S", "pump then"));
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "short pushes ignored"}, {"fix", "retry"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 6);
  auto nav = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(nav, "Already answered in this run"));
  CHECK(base::contains(nav, "tried   stream.ring -> worker at stream.ring: not_here | stream.ring not_here: the flaw is in the pump"));
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[4].req), "stream.ring already answered in this run (not_here"));
  CHECK(base::contains(rig.ticket_text("T-0001"), "status  closed"));
}

TEST_CASE("engine: a ticket whose @change waits for approval is not run again") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream.ring", "M", "y"));
  rig.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "consumer needs to drain the ring"},
                            {"proposal", "~ @block stream.ring\n+ fn reset() -> void"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  auto calls = rig.model.calls.size();
  auto again = rig.engine->run_ticket("T-0001");
  REQUIRE_FALSE(again);
  CHECK(base::contains(again.error().message, "T-0001 waits for C-0001"));
  CHECK(base::contains(again.error().message, "karkas approve C-0001"));
  CHECK(rig.model.calls.size() == calls);
}

TEST_CASE("engine: [routing] escalate moves a failing worker along a chain of any tier names") {
  auto cfg = test::test_config();
  cfg.models["ds_flash"] = cfg.models["cheap"];
  cfg.models["ds_pro"] = cfg.models["strong"];
  cfg.block_tiers = {{"stream.ring", "ds_flash"}};
  cfg.escalate = {"ds_flash", "ds_pro"};
  Rig rig(true, cfg);
  rig.tests.fn = [](const std::vector<std::string>&) { return failing(); };
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring drops"));
  for (int i = 0; i < 4; ++i) rig.model.tool("report", {{"status", "fixed"}, {"cause", "maybe"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  std::vector<std::string> tiers;
  for (std::size_t i = 1; i < rig.model.calls.size(); ++i) tiers.push_back(rig.model.calls[i].tier);
  CHECK(tiers == std::vector<std::string>{"ds_flash", "ds_flash", "ds_pro", "ds_pro"});
  CHECK(base::contains(rig.ticket_text("T-0001"), "status  escalated"));
  CHECK(agents::next_tier(cfg, "ds_pro").empty());
  CHECK(agents::next_tier(test::test_config(), "cheap") == "medium");
}

// A client answers for every tier there, and karkas.toml need not name a model (T-0021).
TEST_CASE("engine: in the mode mcp without models an agent that failed goes a tier up too") {
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.models.clear();
  Rig rig(true, cfg);
  std::vector<std::string> want;
  SUBCASE("the worker") {
    rig.tests.fn = [](const std::vector<std::string>&) { return failing(); };
    rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring drops"));
    for (int i = 0; i < 6; ++i) rig.model.tool("report", {{"status", "fixed"}, {"cause", "maybe"}});
    want = {"strong", "cheap", "cheap", "medium", "medium", "strong", "strong"};
  }
  SUBCASE("the navigator") {
    rig.model.tool("dispatch", dispatch("stream", "S", "ring drops"));  // and then it says nothing
    want = {"strong", "medium", "strong"};
  }
  SUBCASE("the tester of a test that is wrong") {
    rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring drops"));
    rig.model.tool("report", {{"status", "needs_tester"}, {"cause", "the contract test samples fill too early"}});
    for (int i = 0; i < 3; ++i) rig.model.tool("report", {{"status", "failed"}, {"cause", "no idea"}});
    want = {"strong", "cheap", "cheap", "medium", "strong"};
  }
  const auto r = rig.engine->debug("crackle", {});
  std::vector<std::string> tiers;
  for (std::size_t i = 0; i < std::min(rig.model.calls.size(), want.size()); ++i) tiers.push_back(rig.model.calls[i].tier);
  CHECK(tiers == want);
  CHECK(base::contains(rig.ticket_text("T-0001"), "status  escalated"));
}

TEST_CASE("engine: in a ticket the worker brings an unfrozen api/ in line with the card") {
  Rig rig;
  project::StateStore st(rig.p.path());
  REQUIRE(st.freeze_api("stream.pump", "x"));  // the project went through approve api; ring was unfrozen
  // The approved change added reset() to the card: api/ is behind it (D04).
  auto card = rig.p / "blocks/stream/ring/block.ksl";
  auto text = test::read(card);
  text.insert(text.find("\nfn      capacity()"), "\nfn      reset()");
  test::write(card, text);
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "card gained reset"));
  rig.model.tool("edit_file", {{"path", "api/ring.hpp"},
                               {"old", "  [[nodiscard]] virtual std::size_t fill() const = 0;"},
                               {"new", "  [[nodiscard]] virtual std::size_t fill() const = 0;\n  virtual void reset() = 0;"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() declared and implemented"}, {"api", "changed"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[1].req), "unfrozen and behind its card"));
  CHECK(base::contains(test::read(rig.p / "blocks/stream/ring/api/ring.hpp"), "virtual void reset() = 0;"));
  // Without auto_approve the freeze is the human's: the note says so and names no step for a client.
  CHECK(base::contains(rig.ticket_text("T-0001"),
                       "api     stream.ring: changed to the card; a human freezes it with `karkas approve api stream.ring`"));
  auto frozen = project::StateStore(rig.p.path()).load();
  REQUIRE(frozen);
  CHECK_FALSE(frozen->frozen_api.contains("stream.ring"));
}

TEST_CASE("engine: with auto_approve the api a worker brought in line with an approved card is frozen by the program (ADR 0029)") {
  auto cfg = test::test_config();
  cfg.auto_approve = true;
  Rig rig(true, cfg);
  REQUIRE(project::StateStore(rig.p.path()).freeze_api("stream.pump", "x"));  // went through approve api; ring was unfrozen
  auto card = rig.p / "blocks/stream/ring/block.ksl";
  auto text = test::read(card);
  text.insert(text.find("\nfn      capacity()"), "\nfn      reset()");
  test::write(card, text);
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "card gained reset"));
  rig.model.tool("edit_file", {{"path", "api/ring.hpp"},
                               {"old", "  [[nodiscard]] virtual std::size_t fill() const = 0;"},
                               {"new", "  [[nodiscard]] virtual std::size_t fill() const = 0;\n  virtual void reset() = 0;"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() declared and implemented"}, {"api", "changed"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto ticket = rig.ticket_text("T-0001");
  CHECK(base::contains(ticket, "api     stream.ring: changed to the card and frozen (auto_approve)"));
  CHECK_FALSE(base::contains(ticket, "karkas approve api"));
  auto st = project::StateStore(rig.p.path()).load();
  REQUIRE(st);
  REQUIRE(st->frozen_api.contains("stream.ring"));
  auto s = project::load_schema(rig.p.path());
  REQUIRE(s);
  CHECK(st->frozen_api.at("stream.ring") == analysis::block_api_hash(analysis::collect_code_files(*s), "stream.ring"));
}

TEST_CASE("engine: a worker tunes a constant of a frozen api/, which stays frozen with the new hash") {
  Rig rig;
  test::write(rig.p / "blocks/stream/ring/api/limits.hpp", "#pragma once\nnamespace wk {\ninline constexpr int kMaxFrames = 4096;\n}\n");
  auto hash = [&] {
    auto s = project::load_schema(rig.p.path());
    REQUIRE(s);
    return analysis::block_api_hash(analysis::collect_code_files(*s), "stream.ring");
  };
  project::StateStore st(rig.p.path());
  REQUIRE(st.freeze_api("stream.ring", hash()));
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "a bigger ring"));
  rig.model.tool("edit_file", {{"path", "api/limits.hpp"}, {"old", "4096"}, {"new", "8192"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "kMaxFrames 4096 -> 8192"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("allow 8192 frames");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[1].req), "frozen: its declarations"));
  CHECK(base::contains(test::read(rig.p / "blocks/stream/ring/api/limits.hpp"), "8192"));
  auto state = st.load();
  REQUIRE(state);
  CHECK(state->frozen_api.at("stream.ring") == hash());  // no D05: the frozen hash follows the values
  // The verification re-tests the dependents of the edited api/ (12.4).
  bool dependents = false;
  for (const auto& c : rig.tests.calls) dependents = dependents || std::find(c.begin(), c.end(), "dsp.chain") != c.end();
  CHECK(dependents);
  CHECK(base::contains(rig.ticket_text("T-0001"), "constants tuned or added, declarations unchanged (re-frozen)"));
}

TEST_CASE("engine: the orchestrator's change that changes no card is refused by the tool and corrected") {
  Rig rig;
  rig.model.tool("propose_change", {{"reason", "ring needs reset"}, {"diff", "~ @block stream.ring"}});
  rig.model.tool("propose_change", {{"reason", "ring needs reset"}, {"diff", "~ @block stream.ring\n+ fn reset() -> void"}});
  auto r = rig.engine->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 2);
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[1].req), "the change cannot be proposed"));
  CHECK(base::contains(rig.ticket_text("T-0001"), "C-0001 needs human approval"));
}

TEST_CASE("engine: a small block answers an ask with its code, no model is asked (ADR 0088)") {
  auto cfg = test::test_config();
  cfg.ask_code_bytes = 12288;
  Rig rig(true, cfg);
  auto a = rig.engine->ask("stream.pump", "at what rate does the pump push?", "");
  REQUIRE(a);
  CHECK(rig.model.calls.empty());
  CHECK(base::contains(*a, "=== blocks/stream/pump/impl/pump.cpp"));
  CHECK_FALSE(base::contains(*a, "tests/"));
  // Over the limit the agent of the block answers as before.
  cfg.ask_code_bytes = 100;
  Rig big(true, cfg);
  big.model.tool("answer", {{"text", "48k"}});
  CHECK(big.engine->ask("stream.pump", "rate?", "").value() == "48k");
}

TEST_CASE("engine: the orchestrator knows what the user decided and what was tried (ADR 0088)") {
  Rig rig;
  REQUIRE(project::note_now(rig.p.path(), {.decided = {"no resampling"}, .tried = {"a bigger ring: still crackles"}}));
  rig.model.tool("close", {{"verdict", "not_a_bug"}});
  REQUIRE(rig.engine->task("nothing"));
  const auto sent = test::ScriptedModel::request_text(rig.model.calls[0].req);
  CHECK(base::contains(sent, "decided no resampling"));
  CHECK(base::contains(sent, "tried a bigger ring: still crackles"));
}

TEST_CASE("engine: ask() cuts a long answer on a word boundary, never inside a character") {
  Rig rig;
  std::string longer;
  for (int i = 0; i < 80; ++i) longer += "слово ";
  rig.model.tool("answer", {{"text", longer}});
  auto a = rig.engine->ask("stream.pump", "rate?", "");
  REQUIRE(a);
  CHECK(a->ends_with("слово..."));
  CHECK(base::estimate_tokens(*a) <= 82);
}

TEST_CASE("engine: the schema agents get no probes tool without probe data, the journal keeps what the model saw") {
  Rig rig;
  rig.model.tool("close", {{"verdict", "not_a_bug"}});
  auto r = rig.engine->task("nothing");
  REQUIRE(r);
  bool probes = false;
  for (const auto& t : rig.model.calls[0].req.tools) probes = probes || t.name == "probes";
  CHECK_FALSE(probes);
  auto runs = test::open_index(rig.p.path())->runs();
  REQUIRE_FALSE(runs.empty());
  bool found = false;
  for (const auto& e : std::filesystem::directory_iterator(rig.p / ".karkas/runs")) {
    if (!e.is_regular_file()) continue;
    auto text = test::read(e.path());
    if (base::contains(text, "\"kind\":\"start\"") && base::contains(text, "You are the ORCHESTRATOR") &&
        base::contains(text, "\"context\":\"idea ")) {
      found = true;
    }
  }
  CHECK(found);
}

TEST_CASE("engine: [effort] per role reaches the request, other roles keep the tier's effort") {
  auto cfg = test::test_config();
  cfg.role_effort = {{"orchestrator", "low"}};
  cfg.models["medium"].effort = "high";
  CHECK(cfg.max_output_tokens_routing == 0);  // off by default
  cfg.max_output_tokens_routing = 2048;
  Rig rig(true, cfg);
  rig.model.tool("dispatch", dispatch("stream", "S", "x"));
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "y"));
  rig.model.tool("report", {{"status", "fixed"}, {"cause", "c"}, {"fix", "f"}});
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  CHECK(rig.model.calls[0].req.effort == "low");   // orchestrator: [effort]
  CHECK(rig.model.calls[0].req.max_tokens == cfg.max_output_tokens_routing);  // schema agents: short answers
  CHECK(rig.model.calls[2].req.max_tokens == cfg.max_output_tokens);          // the worker keeps the full limit
  CHECK(rig.model.calls[1].req.effort == "high");  // navigator on medium: the tier's effort
}

TEST_CASE("engine: tuning a constant of a shared block leaves its card valid (no hist line in a shared card)") {
  Rig rig;
  test::write(rig.p / "blocks/shared/types/api/consts.hpp", "#pragma once\nnamespace wk {\ninline constexpr int kRate = 48000;\n}\n");
  auto s = project::load_schema(rig.p.path());
  REQUIRE(s);
  project::StateStore st(rig.p.path());
  REQUIRE(st.freeze_api("shared.types", analysis::block_api_hash(analysis::collect_code_files(*s), "shared.types")));
  rig.model.tool("dispatch", dispatch("shared.types", "S", "a tunable number"));
  rig.model.tool("edit_file", {{"path", "api/consts.hpp"}, {"old", "48000"}, {"new", "44100"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "kRate 48000 -> 44100"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("use 44100 Hz");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(rig.ticket_text("T-0001"), "status  closed"));
  CHECK_FALSE(base::contains(test::read(rig.p / "blocks/shared/types/block.ksl"), "hist"));
  auto after = project::load_schema(rig.p.path());
  REQUIRE(after);
  CHECK_FALSE(project::has_errors(project::check_schema(*after)));
}

TEST_CASE("engine: answers cut at the output limit get a decide-now nudge with their last thoughts, each time") {
  Rig rig;
  auto cut = [](const std::string& thought) {
    return [thought](const models::Request&) {
      models::Response r;
      r.stop_reason = "max_tokens";
      r.usage = {10, 4096, 0, 0, 0};
      models::ContentBlock b;
      b.type = models::ContentBlock::Type::Other;
      b.text = thought;
      b.raw_json = R"({"type":"reasoning"})";
      r.content.push_back(b);
      return r;
    };
  };
  rig.model.then(cut("first: the pickups need a Slow kind"));
  rig.model.then(cut("second: so the change is a note line in rules.pickups"));
  rig.model.tool("close", {{"verdict", "not_a_bug"}});
  auto r = rig.engine->task("nothing");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 3);
  auto last = test::ScriptedModel::request_text(rig.model.calls[2].req);
  CHECK(base::contains(last, "cut at the output limit"));
  CHECK(base::contains(last, "second: so the change is a note line in rules.pickups"));
  CHECK(base::contains(rig.ticket_text("T-0001"), "status  closed"));
}

TEST_CASE("engine: an api/ unfrozen long ago and in line with its card is not presented as work to do") {
  Rig rig;
  project::StateStore st(rig.p.path());
  REQUIRE(st.freeze_api("stream.pump", "x"));  // ring unfrozen, its card unchanged (no D04)
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "a fix inside the ring"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "nothing in api/"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("tidy the ring");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto worker = test::ScriptedModel::request_text(rig.model.calls[1].req);
  CHECK(base::contains(worker, "unfrozen but already in line with its card"));
  CHECK_FALSE(base::contains(worker, "behind its card"));
  // New constants are never a card's business: allowed as in a frozen api/ (flappy T-0014, where
  // "only what the card names" made the worker of config refuse three new constants).
  CHECK(base::contains(worker, "add new constexpr constants and change values of constants when the ticket needs them"));
}

TEST_CASE("engine: the orchestrator of a feature sees the approved changes of its ticket as the agreed scope") {
  Rig rig;
  rig.model.tool("propose_change", {{"reason", "the ring can be reset by the pump"}, {"diff", "~ @block stream.ring\n+ fn reset() -> void"}});
  auto r = rig.engine->task("reset the stream on stop");
  REQUIRE(r);
  REQUIRE(rig.engine->approve("C-0001"));
  CHECK(base::contains(rig.ticket_text("T-0001"), "note    C-0001 approved"));
  rig.model.tool("close", {{"verdict", "done"}});
  auto again = rig.engine->run_ticket("T-0001");
  REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
  auto orch = test::ScriptedModel::request_text(rig.model.calls.back().req);
  CHECK(base::contains(orch, "Approved changes of this ticket (the agreed scope"));
  CHECK(base::contains(orch, "- C-0001 (stream.ring): the ring can be reset by the pump"));
}

TEST_CASE("engine: a run stopped after a finished leaf keeps that leaf's result lines") {
  Rig rig;
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring part"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "ring gains reset"}, {"files", {"impl/ring.cpp"}}});
  rig.model.tool("dispatch", dispatch("stream.pump", "S", "pump part"));
  rig.model.then([&](const models::Request&) {
    for (const auto& a : models::active_runs(rig.p.path())) {
      if (a.role == "worker") REQUIRE(models::request_stop(rig.p.path(), a.journal));
    }
    return test::tool_response("read_file", {{"path", "impl/pump.cpp"}});
  });
  auto r = rig.engine->task("reset the stream on stop");
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  open"));
  CHECK(base::contains(t, "status  stopped\nfix     stream.ring: ring gains reset\nfiles   stream.ring: impl/ring.cpp"));
  auto stopped_at = t.find("status  stopped");
  REQUIRE(stopped_at != std::string::npos);
  CHECK(t.find("\nstate   ", stopped_at) != std::string::npos);
  // Continued: the stopped result carries the state fingerprint, so the orchestrator hears that
  // nothing changed since, not that the result comes from "an older run".
  rig.model.tool("close", {{"verdict", "done"}, {"note", "the pump part comes in another ticket"}});
  auto again = rig.engine->run_ticket("T-0001");
  REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
  auto orch = test::ScriptedModel::request_text(rig.model.calls.back().req);
  CHECK(base::contains(orch, "Nothing changed in the cards or api/ since the last result."));
  CHECK_FALSE(base::contains(orch, "without a state fingerprint"));
}

TEST_CASE("engine: a feature that gives a leaf new invariants has the tester add their contract tests") {
  auto cfg = test::test_config();
  cfg.auto_approve = true;
  Rig rig(true, cfg);
  rig.model.tool("propose_change", {{"reason", "the ring can be reset"},
                                    {"diff", "~ @block stream.ring\n+ fn reset() -> void\n+ inv reset() leaves the ring empty"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "implement reset"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "contract test: reset leaves the ring empty"}, {"files", "tests/contract/ring_reset.cpp"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);
  auto tester = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(tester, "gained these invariants in this ticket"));
  CHECK(base::contains(tester, "- reset() leaves the ring empty"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "tester       at=stream.ring"));
  CHECK(base::contains(t, "tests   stream.ring: contract tests for 1 new invariant(s) by the tester"));
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("engine: with the tester switched off the new invariants get no tester, a named tester still runs (ADR 0093)") {
  auto cfg = test::test_config();
  cfg.auto_approve = true;
  cfg.tester_on = false;
  Rig rig(true, cfg);
  rig.model.tool("propose_change", {{"reason", "the ring can be reset"},
                                    {"diff", "~ @block stream.ring\n+ fn reset() -> void\n+ inv reset() leaves the ring empty"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "implement reset"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(rig.model.calls.size() == 4);  // orchestrator twice, the worker, the orchestrator's close: no tester
  auto t = rig.ticket_text("T-0001");
  CHECK_FALSE(base::contains(t, "tester       at=stream.ring"));
  CHECK_MESSAGE(base::contains(t, "stream.ring: 1 new invariant(s), not covered by tests: the tester is switched off"), t);
  CHECK(base::contains(t, "status  closed"));

  Rig named(true, cfg);
  named.model.tool("dispatch", dispatch("stream.ring", "S", "cover the overrun"));
  named.model.tool("report", {{"status", "done"}, {"fix", "contract test of the overrun"}, {"files", "tests/contract/ring_overrun.cpp"}});
  named.model.tool("close", {{"verdict", "done"}});
  auto n = named.engine->task("cover the overrun", "", "tester");
  REQUIRE_MESSAGE(n, (n ? "" : n.error().str()));
  CHECK_MESSAGE(base::contains(test::ScriptedModel::request_text(named.model.calls.at(1).req), "You are the TESTER"),
                test::ScriptedModel::request_text(named.model.calls.at(1).req));
}

TEST_CASE("engine: Auto (auto_approve) approves a proposed change and the orchestrator goes on in the same run") {
  auto cfg = test::test_config();
  cfg.auto_approve = true;
  Rig rig(true, cfg);
  rig.model.tool("propose_change", {{"reason", "the ring can be reset"}, {"diff", "~ @block stream.ring\n+ fn reset() -> void"}});
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "implement reset"));
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  edit::ChangeStore changes(rig.p.path());
  auto c = changes.load("C-0001");
  REQUIRE(c);
  CHECK(c->status.value == "approved");
  CHECK(base::contains(test::read(rig.p / "blocks/stream/ring/block.ksl"), "fn      reset() -> void"));
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "C-0001 approved automatically (auto_approve)"));
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "fix     stream.ring: reset() implemented"));
}

TEST_CASE("engine: a descent that reaches a member's block delegates the ticket to them (ADR 0065)") {
  Rig rig;
  REQUIRE(base::write_file(rig.p.path() / "team.ksl", "@team wavkit\norganizer host\nmember alice\nassign stream.ring alice\n"));
  rig.model.tool("dispatch", dispatch("stream", "S", "frames dropped"));
  rig.model.tool("dispatch", dispatch("stream.ring", "S", "ring drops"));
  auto r = rig.engine->debug("crackle", {});
  REQUIRE(r);
  auto t = rig.ticket_text("T-0001");
  CHECK(base::contains(t, "status  delegated"));
  CHECK(base::contains(t, "delegate"));
  CHECK(base::contains(t, "at=stream.ring to=alice"));
  CHECK(rig.model.calls.size() == 2);  // no worker ran in alice's block
}
