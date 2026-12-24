// Requests the human limits to blocks or gives to a named agent, and messages about a ticket (docs/adr/0034, 0072): the chat of
// karkas-gui in block mode runs `karkas task --block <id>`, in ticket mode `karkas ticket run <id>
// --note "..."`.
#include <doctest/doctest.h>

#include "kk/agents/engine.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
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
  Rig() {
    agents::EngineOptions o;
    o.providers = model.factory();
    o.tests = &tests;
    auto e = agents::Engine::create(p.path(), test::test_config(), o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
  }
  std::string ticket(const std::string& id = "T-0001") { return test::read(p / ".karkas/tickets" / (id + ".ksl")); }
  std::string request(std::size_t i) { return test::ScriptedModel::request_text(model.calls.at(i).req); }
};

}  // namespace

TEST_CASE("scope: a request limited to a leaf starts at its worker, without an orchestrator decision first") {
  Rig rig;
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("the ring can be reset", "stream.ring");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 2);  // the worker, then the orchestrator closes the feature
  CHECK(base::contains(rig.request(0), "the ring can be reset"));
  CHECK_FALSE(base::contains(rig.request(0), "Decide: dispatch"));  // the first run was a worker's
  CHECK(base::contains(rig.request(1), "The human limited this ticket to stream.ring"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "scope   stream.ring"));
  CHECK(base::contains(t, "L0 human        at=root pick=stream.ring why=\"the human limited the request to this block\""));
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("scope: a request limited to a group starts at its navigator and the orchestrator dispatches only inside it") {
  Rig rig;
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "the ring keeps the frames"}});  // navigator at stream
  rig.model.tool("report", {{"status", "done"}, {"fix", "the ring can be reset"}});
  rig.model.tool("dispatch", {{"block", "dsp"}, {"difficulty", "S"}, {"why", "the effect chain too"}});  // orchestrator: refused, outside
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("reset the stream on stop", "stream");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 4);
  CHECK(base::contains(rig.request(0), "Decide: dispatch to a child or report not_here"));  // the navigator of stream first
  // The refused dispatch came back to the orchestrator as a tool error, in the same run.
  CHECK(base::contains(rig.request(3), "the human limited this ticket to stream"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "L1 navigator    at=stream"));
  CHECK_FALSE(base::contains(t, "pick=dsp"));
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("scope: an unknown block is refused before a ticket exists") {
  Rig rig;
  auto r = rig.engine->task("anything", "stream.nowhere");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "unknown block stream.nowhere"));
  CHECK_FALSE(std::filesystem::exists(rig.p / ".karkas/tickets/T-0001.ksl"));
  CHECK(rig.model.calls.empty());
}

TEST_CASE("scope: a message about a ticket becomes a fact of the human and runs it again, also when closed") {
  Rig rig;
  rig.model.tool("close", {{"verdict", "done"}, {"note", "reset exists already"}});
  REQUIRE(rig.engine->task("the ring can be reset"));
  CHECK(base::contains(rig.ticket(), "status  closed"));
  rig.model.tool("close", {{"verdict", "done"}, {"note", "seek resets too"}});
  auto r = rig.engine->run_ticket("T-0001", false, "also reset the ring on seek");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 2);
  CHECK(base::contains(rig.request(1), "human: also reset the ring on seek"));
  CHECK(base::contains(rig.ticket(), "fact    human: also reset the ring on seek"));
  // Without a message a closed ticket still needs --force.
  auto again = rig.engine->run_ticket("T-0001");
  REQUIRE(again);
  CHECK(base::contains(*again, "is closed"));
  CHECK(rig.model.calls.size() == 2);
}

TEST_CASE("scope: several selected blocks go to the orchestrator first, which sees them and stays among them") {
  Rig rig;
  rig.model.tool("dispatch", {{"block", "io"}, {"difficulty", "S"}, {"why", "the reader too"}});  // refused: not selected
  rig.model.tool("propose_change", {{"reason", "io reports it"}, {"diff", "~ @block io\n+ note reports the drop"}});  // refused: its card too
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "the ring keeps the frames"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "the ring can be reset"}});
  rig.model.tool("close", {{"verdict", "done"}});
  // Repeats and blocks inside a selected one are dropped.
  auto r = rig.engine->task("reset everything on stop", "stream.ring, dsp, stream.ring, dsp.gain");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);
  CHECK(base::contains(rig.request(0), "--- the blocks the human selected"));
  CHECK(base::contains(rig.request(0), "The human limited this ticket to stream.ring, dsp and the blocks inside"));
  CHECK(base::contains(rig.request(1), "the human limited this ticket to stream.ring, dsp"));
  CHECK(base::contains(rig.request(2), "the cards of io are outside"));
  // The worker knows the bounds as well.
  CHECK(base::contains(rig.request(3), "no other block may change"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "scope   stream.ring, dsp\n"));
  CHECK_FALSE(base::contains(t, "pick=io"));
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("agent: the tester the human named takes the request at the block the orchestrator picks") {
  Rig rig;
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "its overrun test"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "a test of the overrun"}, {"files", "tests/contract/ring_test.cpp"}});
  auto r = rig.engine->task("cover the overrun of the ring", "stream.ring", "tester");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 2);  // the orchestrator also with one block selected; no closing decision
  CHECK(base::contains(rig.request(0), "The human asked for the tester by name"));
  CHECK(base::contains(rig.request(1), "You are the TESTER"));
  CHECK(base::contains(rig.request(1), "cover the overrun of the ring"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "agent   tester"));
  CHECK(base::contains(t, "L2 tester       at=stream.ring"));
  CHECK_FALSE(base::contains(t, " worker "));
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("agent: the named tester's failing tests go to the human, not to a worker") {
  Rig rig;
  rig.tests.fn = [](const std::vector<std::string>&) { return build::TestRun{true, false, "", {}, "fail: overrun"}; };
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "its overrun test"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "a test of the overrun"}, {"cause", "the ring loses a frame"}});
  REQUIRE(rig.engine->task("cover the overrun of the ring", "", "tester"));
  CHECK(rig.model.calls.size() == 2);
  CHECK(base::contains(rig.ticket(), "status  escalated"));
  CHECK(base::contains(rig.ticket(), "--agent worker"));
}

TEST_CASE("agent: the worker the human named is picked by the orchestrator, never through a group") {
  Rig rig;
  rig.model.tool("dispatch", {{"block", "stream"}, {"difficulty", "S"}, {"why", "somewhere there"}});  // refused: a group
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "the ring"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});
  REQUIRE(rig.engine->task("the ring can be reset", "", "worker"));
  REQUIRE(rig.model.calls.size() == 3);
  CHECK(base::contains(rig.request(1), "the human asked for the worker: stream is a group"));
  CHECK(base::contains(rig.ticket(), "status  closed"));
  // The next message without a name goes the usual way again.
  rig.model.tool("close", {{"verdict", "done"}});
  REQUIRE(rig.engine->run_ticket("T-0001", false, "also on seek"));
  CHECK_FALSE(base::contains(rig.ticket(), "agent   worker"));
  CHECK_FALSE(base::contains(rig.request(3), "asked for the worker by name"));
}

TEST_CASE("agent: the architect the human named works inside the group, an unknown agent is refused before a ticket exists") {
  Rig rig;
  auto bad = rig.engine->task("anything", "", "painter");
  REQUIRE_FALSE(bad);
  CHECK(base::contains(bad.error().message, "no agent painter"));
  CHECK_FALSE(std::filesystem::exists(rig.p / ".karkas/tickets/T-0001.ksl"));
  rig.model.tool("dispatch", {{"block", "stream"}, {"difficulty", "M"}, {"why", "its design"}});
  rig.model.tool("report", {{"status", "done"}, {"summary", "the purpose of stream names the reset"}});
  REQUIRE(rig.engine->task("split the stream", "", "architect"));
  REQUIRE(rig.model.calls.size() == 2);
  CHECK(base::contains(rig.request(1), "change the design inside group stream"));
  CHECK(base::contains(rig.request(1), "split the stream"));
  CHECK(base::contains(rig.ticket(), "L1 architect    at=stream"));
}
