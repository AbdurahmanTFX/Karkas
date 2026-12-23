// Agents in mode "mcp" (docs/adr/0024): the same engine and protocol as with an API; an MCP
// client — here a thread playing Claude Code — is the model and answers every turn through the
// queue (kk_agent_next / kk_agent_act).
#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <ctime>
#include <utility>

#include "kk/agents/engine.hpp"
#include "kk/agents/launcher.hpp"
#include "kk/agents/mcp_turns.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "kk/test/support.hpp"
#include "scripted.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

std::string turn_id(const std::string& text) {
  // "TURN <id> · ..."
  if (!text.starts_with("TURN ")) return {};
  auto end = text.find(' ', 5);
  return text.substr(5, end == std::string::npos ? std::string::npos : end - 5);
}

}  // namespace

TEST_CASE("mcp mode: a bug ticket runs the same descent with an MCP client as the model") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;  // no providers: the engine builds its own — the MCP bridge in this mode
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  std::atomic<bool> done{false};
  std::vector<std::string> seen;  // who was served, in order
  std::string worker_after_read;  // what the worker saw after its read_file
  std::string worker_delta;       // its next turn through kk_agent_next(run, after)
  std::thread client([&] {
    agents::McpTurns turns(p.path());
    while (!done) {
      auto text = turns.next("", 1, false);
      auto id = turn_id(text);
      if (id.empty()) continue;
      auto call = [&](const json& calls) {
        auto r = turns.act(id, "", calls.dump(), 20);
        return r ? *r : r.error().message;
      };
      if (core::contains(text, "orchestrator at the project")) {
        seen.emplace_back("orchestrator");
        CHECK(core::contains(text, "=== SYSTEM ==="));
        CHECK(core::contains(text, "dispatch("));
        CHECK(core::contains(text, "Claude Code subagent karkas-strong"));
        auto r = call(json::array({{{"name", "dispatch"},
                                    {"input", {{"block", "stream"}, {"suspect", {"stream", "dsp"}}, {"difficulty", "M"},
                                               {"why", "frames dropped before dsp; ring runs empty"}}}}}));
        CHECK(core::contains(r, "ended"));
      } else if (core::contains(text, "navigator at stream")) {
        seen.emplace_back("navigator");
        call(json::array({{{"name", "dispatch"},
                           {"input", {{"block", "stream.ring"}, {"suspect", {"stream.ring", "stream.pump"}},
                                      {"ruled_out", {"stream.pump"}}, {"difficulty", "M"}, {"why", "drops at wraparound"}}}}}));
      } else if (core::contains(text, "worker at stream.ring")) {
        seen.emplace_back("worker");
        // An unknown tool is refused at once, before the engine sees it.
        auto bad = turns.act(id, "", json::array({{{"name", "rm_rf"}, {"input", json::object()}}}).dump(), 5);
        CHECK_FALSE(bad);
        // The worker reads its own file through the agent's tool, then reports.
        worker_after_read = call(json::array({{{"name", "read_file"}, {"input", {{"path", "impl/ring.cpp"}}}}}));
        auto next = turn_id(worker_after_read);
        REQUIRE_FALSE(next.empty());
        id = next;
        // An answer whose results are not ready within wait_s: the client comes back with
        // kk_agent_next(run, after=<its last turn>) and gets only what is new, not the whole turn.
        auto later = turns.act(id, "", json::array({{{"name", "list_dir"}, {"input", {{"path", "impl"}}}}}).dump(), 0);
        REQUIRE(later);
        CHECK(core::contains(*later, "after=\"" + id + "\""));
        auto run = id.substr(0, id.rfind('-')) + ".jsonl";
        auto fresh = turns.next(run, 20, false);  // a client new to the run (a subagent) gets all of it
        CHECK(core::contains(fresh, "=== SYSTEM ==="));
        worker_delta = turns.next(run, 20, false, id);
        id = turn_id(worker_delta);
        REQUIRE_FALSE(id.empty());
        call(json::array({{{"name", "report"},
                           {"input", {{"status", "fixed"}, {"cause", "off-by-one at wraparound"}, {"fix", "mask index with cap-1"},
                                      {"files", {"impl/ring.cpp"}}, {"api", "unchanged"}}}}}));
      }
    }
  });
  auto r = (*e)->debug("crackle in output after ~10 s of playback", {"contract stream.ring/no_drop FAIL"});
  done = true;
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));

  // The same protocol and trail as with an API (engine test "a bug descends the schema ...").
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK(core::contains(t, "status  closed"));
  CHECK(core::contains(t, "L0 orchestrator at=root suspect=stream,dsp pick=stream difficulty=M"));
  CHECK(core::contains(t, "L1 navigator    at=stream suspect=stream.ring,stream.pump ruled_out=stream.pump pick=stream.ring"));
  CHECK(core::contains(t, "outcome=fixed"));
  CHECK(core::contains(test::read(p / "blocks/stream/ring/block.ksl"), "hist    T-0001 off-by-one at wraparound -> mask index"));
  REQUIRE(seen.size() == 3);
  CHECK(seen[0] == "orchestrator");
  CHECK(seen[1] == "navigator");
  CHECK(seen[2] == "worker");
  // The read ran in the worker's sandbox and only its result came back (only what is new).
  CHECK(core::contains(worker_after_read, "=== NEW SINCE YOUR LAST ANSWER ==="));
  CHECK(core::contains(worker_after_read, "--- result of read_file ---"));
  CHECK(core::contains(worker_after_read, "std::atomic"));
  CHECK_FALSE(core::contains(worker_after_read, "=== SYSTEM ==="));
  CHECK(core::contains(worker_delta, "=== NEW SINCE YOUR LAST ANSWER ==="));
  CHECK(core::contains(worker_delta, "--- result of list_dir ---"));
  CHECK(core::contains(worker_delta, "ring.cpp"));
  CHECK_FALSE(core::contains(worker_delta, "=== SYSTEM ==="));
  // The journals say who answered: provider mcp, with an estimate of the client's tokens and cost
  // from the turns (ADR 0026), not a bill.
  auto runs = (*e)->index().runs();
  REQUIRE(runs.size() == 3);
  for (const auto& run : runs) {
    CHECK(run.provider == "mcp");
    CHECK(run.input_tokens > 0);
    CHECK(run.cost_usd > 0.0);
  }
  // Nothing is left in the queue.
  CHECK(llm::McpQueue(p / ".karkas" / "mcp").waiting().empty());
}

TEST_CASE("mcp mode: a turn nobody answers ends the run with a clear message") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 1;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE(e);
  auto r = (*e)->debug("crackle", {});
  // The orchestrator got no answer: the ticket is escalated with the reason, the queue is clean.
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK(core::contains(t, "no MCP client answered"));
  CHECK(llm::McpQueue(p / ".karkas" / "mcp").waiting().empty());
}

TEST_CASE("mcp mode: a turn longer than a client shows loses its middle, never its rules or its task (ADR 0085)") {
  test::TempDir d;
  llm::McpQueue q(d.path() / ".karkas" / "mcp");
  llm::McpTurn t;
  t.id = "A-001";
  t.run = "A.jsonl";
  t.ticket = "T-0001";
  t.role = "worker";
  t.block = "game";
  t.tier = "cheap";
  t.seq = 1;
  t.ts = core::unix_now();
  const std::string big = "the card\n" + std::string(30000, 'a') + "\n" + std::string(60000, 'b') + "\nthe task: jump higher";
  REQUIRE(q.put(t, json{{"id", "A-001"}, {"system", "the rules"}, {"tools", json::array()}, {"messages", {{{"role", "user"}, {"content", {{{"type", "text"}, {"text", big}}}}}}}}.dump()));
  auto text = agents::McpTurns(d.path()).next("A.jsonl", 1, false);
  CHECK_MESSAGE(text.size() < 50000, text.size());
  CHECK(core::contains(text, "the rules"));
  CHECK(core::contains(text, "the card"));
  CHECK(core::contains(text, "the task: jump higher"));
  CHECK(core::contains(text, "characters are left out here"));
}

TEST_CASE("mcp mode: a picture of a tool result is a line that names its file (ADR 0093)") {
  test::TempDir d;
  llm::McpQueue q(d.path() / ".karkas" / "mcp");
  llm::McpTurn t;
  t.id = "D-002";
  t.run = "D.jsonl";
  t.ticket = "T-0001";
  t.role = "designer";
  t.block = "root";
  t.tier = "medium";
  t.seq = 2;
  t.ts = core::unix_now();
  const std::string shot = (d.path() / ".karkas/design/T-0001/1-1-390x844.png").string();
  const json req = {{"id", "D-002"}, {"system", "the rules"}, {"tools", json::array()},
                    {"messages",
                     {{{"role", "user"}, {"content", {{{"type", "text"}, {"text", "look"}}}}},
                      {{"role", "assistant"}, {"content", {{{"type", "tool_use"}, {"id", "u1"}, {"name", "screenshot"}, {"input", json::object()}}}}},
                      {{"role", "user"},
                       {"content",
                        {{{"type", "tool_result"}, {"tool_use_id", "u1"}, {"content", "screenshot 1 (390x844)"},
                          {"images", {{{"media_type", "image/png"}, {"path", shot}}}}}}}}}}};
  REQUIRE(q.put(t, req.dump()));
  auto text = agents::McpTurns(d.path()).next("D.jsonl", 1, false);
  CHECK_MESSAGE(core::contains(text, "screenshot 1 (390x844)\n[image] " + shot), text);
}

TEST_CASE("mcp mode: a run that asks another agent gets that nested run served by the same client") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE(e);
  std::atomic<bool> done{false};
  std::string nested_text;
  std::string orchestrator_again;
  std::thread client([&] {
    agents::McpTurns turns(p.path());
    std::string text;
    while (!done && turn_id(text).empty()) text = turns.next("", 1, false);
    if (done) return;
    auto orch = turn_id(text);
    // The orchestrator asks the agent of a child: the engine runs that agent inside the call.
    auto r = turns.act(orch, "", json::array({{{"name", "ask"}, {"input", {{"block", "stream"}, {"question", "Does the ring drop frames?"}}}}}).dump(), 20);
    REQUIRE(r);
    nested_text = *r;
    auto ask_turn = turn_id(nested_text.substr(nested_text.find("TURN ")));
    REQUIRE_FALSE(ask_turn.empty());
    auto a = turns.act(ask_turn, "", json::array({{{"name", "answer"}, {"input", {{"text", "yes, at the wraparound of the index"}}}}}).dump(), 20);
    REQUIRE(a);
    CHECK(core::contains(*a, "ended"));
    // Back to the orchestrator's run: its next turn carries the answer.
    std::string orch_run = orch.substr(0, orch.rfind('-')) + ".jsonl";
    orchestrator_again = turns.next(orch_run, 20, false);
    auto next = turn_id(orchestrator_again);
    REQUIRE_FALSE(next.empty());
    (void)turns.act(next, "", json::array({{{"name", "escalate"}, {"input", {{"note", "asked; a human decides"}}}}}).dump(), 20);
  });
  auto r = (*e)->debug("crackle", {});
  done = true;
  client.join();
  CHECK(core::contains(nested_text, "waits for this one"));
  CHECK(core::contains(nested_text, "ask at stream"));
  CHECK(core::contains(orchestrator_again, "yes, at the wraparound of the index"));
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK(core::contains(t, "asked; a human decides"));
  CHECK(llm::McpQueue(p / ".karkas" / "mcp").waiting().empty());
}

TEST_CASE("mcp mode: a new run of a role the client has served comes without the parts it has (seen)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE(e);
  std::atomic<bool> done{false};
  std::string second_orchestrator;
  std::thread client([&] {
    agents::McpTurns turns(p.path());
    std::vector<std::string> served;
    int orchestrators = 0;
    while (!done) {
      auto text = turns.next("", 1, false, "", served);
      auto id = turn_id(text);
      if (id.empty()) continue;
      served.push_back(id.substr(0, id.rfind('-')) + ".jsonl");
      auto act = [&](const json& calls) { (void)turns.act(id, "", calls.dump(), 20); };
      if (core::contains(text, "orchestrator at the project")) {
        if (++orchestrators == 1) {
          act(json::array({{{"name", "dispatch"}, {"input", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "ring part"}}}}}));
        } else {
          second_orchestrator = text;
          act(json::array({{{"name", "close"}, {"input", {{"verdict", "done"}, {"note", "in place"}}}}}));
        }
      } else if (core::contains(text, "worker at stream.ring")) {
        act(json::array({{{"name", "report"}, {"input", {{"status", "done"}, {"fix", "ring part done"}}}}}));
      }
    }
  });
  auto r = (*e)->task("tidy the ring");
  done = true;
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  // The second orchestrator run: no system prompt or tools again, the unchanged L0 view collapsed,
  // the trail (which changed) in full.
  REQUIRE_FALSE(second_orchestrator.empty());
  CHECK_FALSE(core::contains(second_orchestrator, "=== SYSTEM ==="));
  CHECK_FALSE(core::contains(second_orchestrator, "=== TOOLS"));
  CHECK(core::contains(second_orchestrator, "the same system prompt and tools (not repeated)"));
  CHECK(core::contains(second_orchestrator, "(unchanged since run "));
  CHECK(core::contains(second_orchestrator, "pick=stream.ring"));
  // The journals hold an estimate of the client's tokens from what went to it and back.
  auto runs = (*e)->index().runs();
  REQUIRE_FALSE(runs.empty());
  for (const auto& run : runs) {
    CHECK(run.provider == "mcp");
    CHECK(run.input_tokens > 0);
    CHECK(run.output_tokens > 0);
    // As a Claude Code session spends them (ADR 0031): what the turn showed written once to a 1-hour cache,
    // the context before it read again.
    CHECK(run.cache_write_tokens > 0);
    CHECK(run.cache_write_1h_tokens == run.cache_write_tokens);
  }
  CHECK(std::filesystem::exists(p / ".karkas/mcp/traffic"));
}

TEST_CASE("mcp mode: a list wait ends as soon as the tickets this server started have ended (ADR 0029)") {
  test::TempDir d;
  agents::McpTurns turns(d.path());
  std::atomic<int> running{1};
  turns.tickets_running = [&] { return running.load(); };
  turns.tickets_status = [&] { return running ? std::string("T-0001: its agents are working.\n") : std::string("T-0001: ended — done.\n  fact   b done: x\n"); };

  // Still running: the wait runs out (1 s) and says nobody waits.
  auto t0 = std::chrono::steady_clock::now();
  auto text = turns.next("", 1, true);
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(900));
  CHECK(core::contains(text, "No agent turn waits."));
  CHECK(core::contains(text, "its agents are working"));

  // Ended while the client waits: the wait of 30 s ends at once, with the result.
  std::thread end_it([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    running = 0;
  });
  t0 = std::chrono::steady_clock::now();
  text = turns.next("", 30, true);
  end_it.join();
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  CHECK(core::contains(text, "have ended"));
  CHECK(core::contains(text, "T-0001: ended — done."));
  CHECK(core::contains(text, "fact   b done: x"));

  // A server that started nothing keeps waiting for turns of other processes.
  turns.tickets_running = [] { return -1; };
  t0 = std::chrono::steady_clock::now();
  text = turns.next("", 1, true);
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(900));
}

TEST_CASE("mcp mode: an ended ticket's result is shown whole once, then as one line (bugs.txt 25)") {
  test::TempDir d;
  core::TicketStore store(d.path());
  auto t = store.create(core::TicketKind::Feature, "human", "a row of three profiles", {});
  REQUIRE(t);
  core::TrailEntry fact;
  fact.type = core::TrailEntry::Type::Fact;
  fact.text = "b done: one row";
  REQUIRE(store.append(t->id, fact));
  REQUIRE(store.add_result(t->id, {{"status", "done", {}, 0}, {"fix", "b: one row of three cells", {}, 0}}));
  std::map<std::string, bool> reported;
  // First time: the result the client reports from (ADR 0029).
  auto first = agents::ended_ticket_text(d.path(), t->id, 0, "log", reported[t->id]);
  CHECK(core::contains(first, t->id + ": ended"));
  CHECK(core::contains(first, "fact   b done: one row"));
  CHECK(core::contains(first, "fix    b: one row of three cells"));
  CHECK_FALSE(core::contains(first, "/clear"));  // not closed: the work on it goes on in this chat
  CHECK(reported[t->id]);
  // Every later status line: one line, the result is not repeated into the client's context.
  auto again = agents::ended_ticket_text(d.path(), t->id, 0, "log", reported[t->id]);
  CHECK(core::contains(again, t->id + ": ended"));
  CHECK_FALSE(core::contains(again, "fact"));
  CHECK_FALSE(core::contains(again, "one row of three cells"));
  CHECK(core::contains(again, "(status done)"));
  CHECK(std::count(again.begin(), again.end(), '\n') == 1);
  CHECK(core::contains(again, "kk_ticket_view"));
  // Closed: a border where the client's chat may be cleared (ADR 0087).
  REQUIRE(store.set_status(t->id, core::TicketStatus::Closed));
  bool told = false;
  CHECK(core::contains(agents::ended_ticket_text(d.path(), t->id, 0, "log", told), "/clear"));
  CHECK_FALSE(core::contains(agents::ended_ticket_text(d.path(), t->id, 0, "log", told), "/clear"));
}

TEST_CASE("mcp mode: a wait for a run that has ended returns at once, not when wait_s runs out (ADR 0029)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  REQUIRE(core::write_file(d.path() / ".karkas" / "runs" / "r1.jsonl",
                           R"({"type":"run_start","ticket":"T-0001","role":"worker","block":"b"})" "\n"
                           R"({"type":"run_end","outcome":"done"})" "\n"));
  agents::McpTurns turns(d.path());
  auto t0 = std::chrono::steady_clock::now();
  auto text = turns.next("r1.jsonl", 30, false);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  CHECK(core::contains(text, "Run r1.jsonl ended: done."));
}

TEST_CASE("mcp mode: a session Karkas started is told to stop when the program it serves was killed") {
  // The window closed during the work and the program ended without a word in its journal: the session went on asking for the next turn,
  // for ever and on the user's account.
  test::TempDir d;
  const auto run = d.path() / ".karkas" / "runs" / "A.jsonl";
  std::filesystem::create_directories(run.parent_path());
  const auto began = [&](int pid) {
    REQUIRE(core::write_file(run, fmt::format(R"({{"type":"run_start","ticket":"","role":"worker","block":"b","pid":{}}})" "\n", pid)));
  };
  const auto marker = agents::RunLauncher::marker(d.path(), "A.jsonl");
  std::filesystem::create_directories(marker.parent_path());
  REQUIRE(core::write_file(marker, "\n"));
  agents::McpTurns turns(d.path());
  began(core::current_pid());
  CHECK(core::contains(turns.next("A.jsonl", 0, false), "No turn of run A.jsonl waits yet"));
  began(999999999);
  const auto ended = turns.next("A.jsonl", 0, false);
  CHECK_MESSAGE(core::contains(ended, "Run A.jsonl ended: its program was stopped."), ended);
  // Who serves by hand may sit in a sandbox that does not see the program, and a person sees that nothing comes.
  std::filesystem::remove(marker);
  CHECK(core::contains(turns.next("A.jsonl", 0, false), "No turn of run A.jsonl waits yet"));
}

TEST_CASE("mcp mode: a wait for a run this project does not have returns at once and says so") {
  // A session that reached the karkas server of another project (OpenCode took its project from the PWD of
  // karkas-gui) asked for its run there: the answer was "no turn waits yet, call again", forever.
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  agents::McpTurns turns(d.path());
  auto t0 = std::chrono::steady_clock::now();
  auto text = turns.next("20261217-132121-285-architect-root.jsonl", 30, false);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  CHECK_MESSAGE(core::contains(text, "No run 20261217-132121-285-architect-root.jsonl in this project (" + d.path().string() + ")"), text);
  CHECK(core::contains(text, "another project"));
}

TEST_CASE("mcp mode: the end of a run names the next run of its ticket and its subagent, never the ticket's result (token-cost-notes 3)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  core::TicketStore store(d.path());
  auto t = store.create(core::TicketKind::Feature, "human", "the script starts at 2", {}, "");
  REQUIRE(t);
  REQUIRE(core::write_file(d.path() / ".karkas" / "runs" / "A.jsonl",
                           R"({"type":"run_start","ticket":"T-0001","role":"worker","block":"b"})" "\n"
                           R"({"type":"run_end","outcome":"done"})" "\n"));
  llm::McpQueue q(d.path() / ".karkas" / "mcp");
  llm::McpTurn next;
  next.id = "B-001";
  next.run = "B.jsonl";
  next.ticket = "T-0001";
  next.role = "tester";
  next.block = "b";
  next.tier = "cheap";
  next.model = "m-cheap";
  next.subagent = "karkas-cheap";
  next.seq = 1;
  next.ts = core::unix_now();
  REQUIRE(q.put(next, R"({"id":"B-001","system":"test it","tools":[],"messages":[{"role":"user","content":"go"}]})"));
  agents::McpTurns turns(d.path());
  int status_calls = 0;
  turns.tickets_status = [&] {
    ++status_calls;
    return std::string("T-0001: ended — closed.\n  fix    the whole result\n");
  };
  // kk_task names the first run, so the main session hands it on without a list.
  CHECK(turns.first_run("T-0001", 1) == "run B.jsonl — T-0001 · tester at b, tier cheap → subagent karkas-cheap");
  auto after = turns.next("A.jsonl", 5, false);
  CHECK_MESSAGE(core::contains(after, "Run A.jsonl ended: done. Next of T-0001: run B.jsonl — T-0001 · tester at b, tier cheap → "
                                      "subagent karkas-cheap. Serve it only if you are karkas-cheap"),
                after);
  CHECK(status_calls == 0);  // the result is the main session's to report, once (bugs.txt 25)
  // The next run taken by another subagent, the ticket closed: nothing is left to serve.
  q.take("B-001");
  REQUIRE(store.set_status("T-0001", core::TicketStatus::Closed));
  auto t0 = std::chrono::steady_clock::now();
  auto ended = turns.next("A.jsonl", 5, false);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3));
  CHECK_MESSAGE(core::contains(ended, "T-0001 has ended (closed): nothing is left to serve"), ended);
  CHECK_FALSE(core::contains(ended, "the whole result"));
}

#ifndef _WIN32  // the stand-in for claude is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: with launch = claude Karkas serves a run itself, with a session on the login and never an API key (ADR 0029)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 60;
  cfg.mcp_launch = "claude";
  // A stand-in for claude: it notes its arguments and environment, then answers the first turn of its run
  // with the orchestrator's escalate through the queue's files, as a session does through kk_agent_act.
  auto fake = p / "fake-claude.sh";
  test::write(fake, R"SH(#!/bin/sh
printf '%s\n' "$@" > "$KK_FAKE_OUT/args"
env > "$KK_FAKE_OUT/env"
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
while [ $# -gt 0 ]; do [ "$1" = "--mcp-config" ] && cfg="$2"; shift; done
turns="$(dirname "$(dirname "$cfg")")/turns"
i=0
while [ ! -f "$turns/$stem-001.req.json" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served by the stand-in session"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("ANTHROPIC_API_KEY", "sk-test-must-not-leak", 1);
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  agents::EngineOptions o;  // no providers: the engine's own MCP bridge, and its launcher
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto r = (*e)->task("the ring can be reset");
  ::unsetenv("ANTHROPIC_API_KEY");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by the stand-in session"));
  auto args = test::read(p / "args");
  CHECK(core::contains(args, "--model\nm-strong\n"));  // the model of the orchestrator's tier
  CHECK(core::contains(args, "--tools\n\n--allowedTools\nmcp__karkas__kk_agent_next\nmcp__karkas__kk_agent_act\n"));
  CHECK(core::contains(args, "--strict-mcp-config"));
  auto env = test::read(p / "env");
  CHECK_FALSE(core::contains(env, "ANTHROPIC_API_KEY"));
  CHECK(core::contains(env, "MCP_TOOL_TIMEOUT=900000"));
  // The run is marked as served by Karkas: a client's kk_agent_next leaves it alone.
  bool marked = false;
  for (const auto& f : std::filesystem::directory_iterator(p / ".karkas/mcp/launch")) marked = marked || f.path().extension() == ".served";
  CHECK(marked);
  auto mcp_json = test::read(p / ".karkas/mcp/launch/mcp.json");
  CHECK(core::contains(mcp_json, "--only-agent"));
}
#endif

#ifndef _WIN32  // the stand-in for claude is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: with launch off a client starts only after the user allowed it (ADR 0075)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 60;
  cfg.mcp_launch = "";
  auto fake = p / "fake-claude.sh";
  test::write(fake, R"SH(#!/bin/sh
touch "$KK_FAKE_OUT/started"
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
while [ $# -gt 0 ]; do [ "$1" = "--mcp-config" ] && cfg="$2"; shift; done
turns="$(dirname "$(dirname "$cfg")")/turns"
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served after the yes"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  const llm::McpQueue queue(p.path() / ".karkas" / "mcp");
  test::write(p / ".karkas/mcp/client_allowed", std::to_string(core::unix_now() - 60));  // a yes to an earlier command
  bool early = false;
  std::thread user([&] {
    // Past the 3 s a client has to take the turn itself: nothing was started. Then the user says yes.
    for (int i = 0; i < 100 && queue.waiting().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::this_thread::sleep_for(std::chrono::seconds(5));
    early = std::filesystem::exists(p / "started");
    queue.allow_client();
  });
  agents::EngineOptions o;
  o.tests = &tests;
  // The clients are looked for in a home of the test: the clients of this machine never start (ADR 0076).
  auto where = std::make_shared<llm::DiscoverOptions>();
  where->home = p.path() / "home";
  where->config_home = p.path() / "home" / ".config";
  where->probe_local = false;
  where->get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  where->find_exe = [f = fake.string()](const std::string& n) { return n == f ? f : std::string(); };
  o.discover = where;
  auto e = agents::Engine::create(p.path(), cfg, o);
  auto r = e ? (*e)->task("the ring can be reset") : kk::Result<std::string>(std::unexpected(e.error()));
  user.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_FALSE(early);
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served after the yes"));
}
#endif

TEST_CASE("mcp mode: a run Karkas serves itself leaves a nested run to a session of that run's tier (ADR 0029)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  REQUIRE(core::write_file(d.path() / ".karkas" / "runs" / "A.jsonl",
                           R"({"type":"run_start","ticket":"T-0001","role":"orchestrator","block":"root"})" "\n"));
  llm::McpQueue q(d.path() / ".karkas" / "mcp");
  llm::McpTurn nested;
  nested.id = "B-001";
  nested.run = "B.jsonl";
  nested.ticket = "T-0001";
  nested.role = "ask";
  nested.block = "game.player";
  nested.tier = "cheap";
  nested.model = "m-cheap";
  nested.seq = 1;
  nested.ts = core::unix_now();
  REQUIRE(q.put(nested, R"({"id":"B-001","system":"answer","tools":[],"messages":[{"role":"user","content":"Question: why?"}]})"));
  agents::McpTurns turns(d.path());
  // Served by a client: the client of the parent gets the nested turn, as before.
  auto as_client = turns.next("A.jsonl", 1, false);
  CHECK(core::contains(as_client, "Your run A.jsonl waits for this one"));
  // Served by Karkas: the nested turn stays for a session of its own tier.
  std::filesystem::remove(d.path() / ".karkas" / "mcp" / "turns" / "B-001.taken");
  REQUIRE(core::write_file(agents::RunLauncher::marker(d.path(), "A.jsonl"), ""));
  auto launched = turns.next("A.jsonl", 1, false);
  CHECK_FALSE(core::contains(launched, "waits for this one"));
  CHECK(core::contains(launched, "No turn of run A.jsonl waits yet"));
}

#ifndef _WIN32  // the stand-in for claude is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: a session that hits the claude.ai usage limit pauses the launches, the turn waits and the try does not count (ADR 0029)") {
  CHECK(agents::RunLauncher::usage_limit(
            R"J({"type":"result","subtype":"success","is_error":true,"api_error_status":429,"api_error":"usage_limit_reached","result":"You've hit your 5-hour limit · resets 11:50pm (Asia/Bishkek)"})J") ==
        "You've hit your 5-hour limit · resets 11:50pm (Asia/Bishkek)");
  CHECK(agents::RunLauncher::usage_limit(R"({"type":"result","is_error":false,"result":"done"})").empty());
  CHECK(agents::RunLauncher::usage_limit(R"({"type":"result","is_error":true,"api_error_status":"429","result":"overloaded"})").empty());

  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 5;  // past the 3 s before a launch, shorter than the pause: without it the turn would time out
  cfg.mcp_launch = "claude";
  // The first session ends at once on the usage limit, as claude -p does; the next one serves the turn.
  auto fake = p / "fake-claude.sh";
  test::write(fake, R"SH(#!/bin/sh
n=$(cat "$KK_FAKE_OUT/starts" 2>/dev/null || echo 0); n=$((n+1)); echo $n > "$KK_FAKE_OUT/starts"
if [ "$n" = 1 ]; then
  echo '{"type":"result","subtype":"success","is_error":true,"api_error_status":429,"api_error":"usage_limit_reached","result":"You'"'"'ve hit your 5-hour limit"}'
  exit 1
fi
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
while [ $# -gt 0 ]; do [ "$1" = "--mcp-config" ] && cfg="$2"; shift; done
turns="$(dirname "$(dirname "$cfg")")/turns"
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served after the pause"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  const int old_retry = agents::RunLauncher::limit_retry_s;
  agents::RunLauncher::limit_retry_s = 8;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  auto waited = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count();
  agents::RunLauncher::limit_retry_s = old_retry;
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(core::contains(ticket, "served after the pause"), ticket);
  CHECK(test::read(p / "starts") == "2\n");  // one failed start, one after the pause: not a third
  CHECK(waited >= 8);                         // it waited for the pause, past mcp_wait_s
  CHECK(llm::McpQueue(p / ".karkas/mcp").paused_until() == 0);
  // The failed start costs nothing and is no row of costs.jsonl.
  CHECK_FALSE(core::contains(core::read_file(p / ".karkas/mcp/launch/costs.jsonl").value_or(""), "\"is_error\":true"));
}
#endif

#ifndef _WIN32  // the stand-in for claude is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: a run whose model's safeguards refuse it goes on at once with the next tier's model (ADR 0029)") {
  CHECK_FALSE(agents::RunLauncher::refusal(
                  R"J({"type":"result","is_error":true,"stop_reason":"refusal","result":"API Error: Sonnet 5.5's safeguards flagged this message (https://www.anthropic.com/legal/aup)."})J")
                  .empty());
  CHECK(agents::RunLauncher::refusal(R"({"type":"result","is_error":false,"stop_reason":"end_turn","result":"done"})").empty());

  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 60;
  cfg.mcp_launch = "claude";
  cfg.roles["orchestrator"] = "medium";  // the first run on m-medium, which refuses
  cfg.mcp_maps.roles["orchestrator"] = "medium";
  {
    agents::RunLauncher l(p.path(), cfg);
    CHECK(l.stronger_model("m-cheap") == "m-medium");
    CHECK(l.stronger_model("m-medium") == "m-strong");
    CHECK(l.stronger_model("m-strong").empty());
  }
  auto fake = p / "fake-claude.sh";
  test::write(fake, R"SH(#!/bin/sh
model=$(printf '%s\n' "$@" | sed -n '/^--model$/{n;p;}')
echo "$model" >> "$KK_FAKE_OUT/models"
if [ "$model" = "m-medium" ]; then
  echo '{"type":"result","subtype":"success","is_error":true,"stop_reason":"refusal","total_cost_usd":0.05,"result":"API Error: the safeguards flagged this message"}'
  exit 1
fi
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
while [ $# -gt 0 ]; do [ "$1" = "--mcp-config" ] && cfg="$2"; shift; done
turns="$(dirname "$(dirname "$cfg")")/turns"
i=0
while [ ! -f "$turns/$stem-001.req.json" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served by the stronger model"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(30));  // at once, not after mcp_wait_s
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by the stronger model"));
  CHECK(test::read(p / "models") == "m-medium\nm-strong\n");
  // The refused try's cost is a row of costs.jsonl (a refusal is billed).
  CHECK(core::contains(core::read_file(p / ".karkas/mcp/launch/costs.jsonl").value_or(""), "\"model\":\"m-medium\""));
}

TEST_CASE("mcp mode: a session of Antigravity is told its project, and its run gets the tokens and the list price (ADR 0090)") {
  test::FixtureCopy p{"wavkit"};
  test::TempDir home{"agy_home"};
  test::write(home / ".gemini/antigravity-cli/settings.json", R"J({"model": "Gemini Helium (High)"})J");
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 30;
  cfg.mcp_launch = "agy";
  core::Price price{1.5, 7.5, 0.075};
  SUBCASE("at the list price of the model Antigravity is set to") {}
  SUBCASE("at the price [prices] gives to Antigravity") {
    price = {2.0, 10.0, 0.5};
    cfg.prices["Antigravity"] = price;
  }
  auto fake = p / "fake-agy.sh";
  // As agy -p --output-format json does: one line at the end, the tokens of the cache apart from the input.
  test::write(fake, R"SH(#!/bin/sh
printf '%s\n%s\n' "$KARKAS_SERVE_PROJECT" "$KARKAS_SERVE_CLIENT" > "$KK_FAKE_OUT/told"
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
turns="$KARKAS_SERVE_PROJECT/.karkas/mcp/turns"
i=0
while [ ! -f "$turns/$stem-001.req.json" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served by agy"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
echo '{"conversation_id":"c1","status":"SUCCESS","response":"Run ended.\n","duration_seconds":7.75,"num_turns":1,"usage":{"input_tokens":16746,"output_tokens":470,"thinking_tokens":202,"cache_read_tokens":24164,"total_tokens":17216}}'
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  core::set_env("KK_FAKE_OUT", p.path().string());
  const std::string old_home = core::home_dir().string();
  core::set_env("HOME", home.path().string());
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto r = (*e)->task("the ring can be reset");
  core::set_env("HOME", old_home);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(test::read(p / "told") == p.path().string() + "\nagy\n");
  auto row = json::parse(test::read(p / ".karkas/mcp/launch/costs.jsonl"), nullptr, false);
  REQUIRE(row.is_object());
  CHECK(row["model"] == "Gemini Helium (High)");
  CHECK(row["usage"]["input_tokens"] == 16746);
  CHECK(row["usage"]["output_tokens"] == 470);
  CHECK(row["usage"]["cache_read_input_tokens"] == 24164);
  CHECK(row["duration_ms"] == 7750);
  CHECK(row["cost_usd"].get<double>() == doctest::Approx((16746 * price.input + 470 * price.output + 24164 * price.cache_read) / 1e6));
  // The ticket's cost line says the same.
  auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(core::contains(ticket, fmt::format("in=16746 out=470 cache_write=0 cache_read=24164 usd={:.4f}", row["cost_usd"].get<double>())), ticket);
}
#endif

TEST_CASE("mcp mode: what a session of any client reported reads like the result of Claude Code (ADR 0090, 0091)") {
  using L = agents::RunLauncher;
  auto tokens = [](const json& j) {
    const auto& u = j["usage"];
    return std::vector<std::int64_t>{u["input_tokens"], u["cache_read_input_tokens"], u["cache_creation_input_tokens"], u["output_tokens"]};
  };
  using Counts = std::vector<std::int64_t>;
  CHECK(L::session_result("Run ended.").empty());
  CHECK(L::session_result("").empty());
  // Claude Code's own line stays as it is.
  const std::string claude = R"({"type":"result","is_error":false,"result":"x","total_cost_usd":0.5,"usage":{"input_tokens":3,"output_tokens":4}})";
  CHECK(L::session_result("{\"type\":\"system\"}\n" + claude + "\n") == claude);

  SUBCASE("Antigravity") {
    auto ok = json::parse(L::session_result(R"({"conversation_id":"c","status":"SUCCESS","response":"ok\n","duration_seconds":1.5,"num_turns":1,"usage":{"input_tokens":10,"output_tokens":2,"cache_read_tokens":3}})"));
    CHECK(ok["is_error"] == false);
    CHECK(L::answer_of(ok.dump()) == "ok");
    CHECK(tokens(ok) == Counts{10, 3, 0, 2});
    CHECK_FALSE(ok.contains("total_cost_usd"));
    auto bad = json::parse(L::session_result(R"({"conversation_id":"","status":"ERROR","response":"","error":"invalid model selection: nope\nAvailable models:\n  x","usage":{"input_tokens":0,"output_tokens":0,"cache_read_tokens":0}})"));
    CHECK(bad["is_error"] == true);
    CHECK(L::answer_of(bad.dump()) == "invalid model selection: nope");
  }
  SUBCASE("Gemini CLI: the input has the cache in it, the total the thinking") {
    auto ok = json::parse(L::session_result(R"({"type":"init","timestamp":"t","session_id":"s","model":"auto"}
{"type":"message","timestamp":"t","role":"assistant","content":"Run ended.","delta":true}
{"type":"result","timestamp":"t","status":"success","stats":{"total_tokens":1500,"input_tokens":1000,"output_tokens":200,"cached":700,"input":300,"duration_ms":42,"tool_calls":3,"models":{"gemini-flash-lite":{"total_tokens":100},"gemini-4-neon":{"total_tokens":1400}}}})"));
    CHECK(tokens(ok) == Counts{300, 700, 0, 500});
    CHECK(ok["model"] == "gemini-4-neon");
    CHECK(ok["duration_ms"] == 42);
    auto bad = L::session_result(R"({"type":"result","timestamp":"t","status":"error","error":{"type":"Error","message":"getaddrinfo ENOTFOUND x"},"stats":{"total_tokens":0,"input_tokens":0,"output_tokens":0,"cached":0}})");
    CHECK(L::connection_failed(bad) == "getaddrinfo ENOTFOUND x");
  }
  SUBCASE("Qwen Code: Claude Code's words, the cache inside the input") {
    auto ok = json::parse(L::session_result(R"({"type":"result","subtype":"success","is_error":false,"duration_ms":9,"num_turns":4,"result":"done","usage":{"input_tokens":1000,"output_tokens":50,"cache_read_input_tokens":600,"total_tokens":1050}})"));
    CHECK(tokens(ok) == Counts{400, 600, 0, 50});
    CHECK(ok["num_turns"] == 4);
    auto bad = L::session_result(R"({"type":"result","subtype":"error_during_execution","is_error":true,"duration_ms":9,"num_turns":1,"usage":{"input_tokens":0,"output_tokens":0},"error":{"message":"429 quota exceeded"}})");
    CHECK(L::answer_of(bad) == "429 quota exceeded");
  }
  SUBCASE("Codex: every turn reports, the cache inside the input") {
    auto ok = json::parse(L::session_result(R"({"type":"thread.started","thread_id":"t"}
{"type":"turn.started"}
{"type":"item.completed","item":{"id":"i","type":"agent_message","text":"Run ended."}}
{"type":"turn.completed","usage":{"input_tokens":1000,"cached_input_tokens":600,"cache_write_input_tokens":100,"output_tokens":80,"reasoning_output_tokens":30}}
{"type":"turn.completed","usage":{"input_tokens":10,"cached_input_tokens":0,"output_tokens":1}})"));
    CHECK(tokens(ok) == Counts{310, 600, 100, 81});
    CHECK(ok["result"] == "Run ended.");
    auto bad = L::session_result("{\"type\":\"turn.started\"}\n{\"type\":\"turn.failed\",\"error\":{\"message\":\"no such model\"}}\n");
    CHECK(L::answer_of(bad) == "no such model");
  }
  SUBCASE("OpenCode: every step reports its tokens and its cost") {  // the lines of opencode 2.2.7
    auto ok = json::parse(L::session_result(R"({"type":"step_start","timestamp":1,"sessionID":"s","part":{"type":"step-start"}}
{"type":"text","timestamp":2,"sessionID":"s","part":{"type":"text","text":"ok"}}
{"type":"step_finish","timestamp":3,"sessionID":"s","part":{"type":"step-finish","reason":"tool-calls","cost":0.25,"tokens":{"input":4015,"output":3,"reasoning":7,"cache":{"read":4736,"write":5}}}}
{"type":"step_finish","timestamp":4,"sessionID":"s","part":{"type":"step-finish","reason":"stop","cost":0.5,"tokens":{"input":1,"output":1,"reasoning":0,"cache":{"read":0,"write":0}}}})"));
    CHECK(tokens(ok) == Counts{4016, 4736, 5, 11});
    CHECK(ok["total_cost_usd"].get<double>() == doctest::Approx(0.75));
    CHECK(ok["result"] == "ok");
    auto bad = L::session_result(R"({"type":"error","timestamp":1,"sessionID":"s","error":{"type":"provider.no-route","message":"Model unavailable: opencode/nope-model"}})");
    CHECK(L::answer_of(bad) == "Model unavailable: opencode/nope-model");
  }
}

TEST_CASE("mcp mode: any MCP client works with zero [models.*] configured (ADR 0055)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  core::Config cfg;  // intentionally empty cfg.models!
  cfg.agents_mode = "mcp";
  cfg.mcp_client = "any";
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  std::string seen_turn;
  std::thread client([&] {
    agents::McpTurns turns(p.path());
    seen_turn = turns.next("", 20, false);
    auto sp = seen_turn.find(' ');
    auto sp2 = seen_turn.find(' ', sp + 1);
    std::string id = seen_turn.substr(sp + 1, sp2 - sp - 1);
    (void)turns.act(id, "done", R"([{"name":"escalate","input":{"note":"answered by generic MCP client"}}])", 10);
  });
  auto r = (*e)->task("add a gain knob");
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(core::contains(seen_turn, "(any MCP client)"));
  CHECK_FALSE(core::contains(seen_turn, "Claude Code subagent"));
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "answered by generic MCP client"));
}

TEST_CASE("mcp mode: with Claude Code as the client every role has a model without [models.*] (ADR 0086)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  core::Config cfg;
  cfg.agents_mode = "mcp";
  cfg.mcp_client = "claude";
  cfg.models["mcp_claude"] = {"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};  // what `karkas ai connect claude` writes
  cfg.mcp_wait_s = 30;
  cfg.mcp_launch = "off";
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  llm::McpTurn seen;
  std::thread client([&] {
    agents::McpTurns turns(p.path());
    turns.set_client("claude");
    auto text = turns.next("", 20, false);
    if (auto w = llm::McpQueue(p.path() / ".karkas" / "mcp").waiting(); !w.empty()) seen = w.front();
    (void)turns.act(turn_id(text), "done", R"([{"name":"escalate","input":{"note":"answered by Claude Code"}}])", 10);
  });
  auto r = (*e)->task("add a gain knob");
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "answered by Claude Code"), test::read(p / ".karkas/tickets/T-0001.ksl"));
  CHECK(seen.tier == "strong");
  CHECK(seen.client == "claude");
  CHECK(seen.model == "claude-sonnet-5-5");
}

TEST_CASE("mcp mode: generalized RunLauncher supports custom template, codex and gemini (ADR 0055)") {
  test::TempDir d{"launch_gen"};
  llm::McpTurn turn;
  turn.run = "20261213-orchestrator.jsonl";
  turn.tier = "strong";
  turn.model = "o3";

  core::Config custom_cfg;
  custom_cfg.mcp_launch = "custom";
  custom_cfg.mcp_launch_template = "my-agent --cfg \"{mcp_config}\" --model {model} --tier {tier} --run {run} --prompt \"{prompt}\"";
  agents::RunLauncher l_custom(d.path(), custom_cfg);
  auto ca = l_custom.command_for(turn);
  REQUIRE(ca.size() == 11);
  CHECK(ca[0] == "my-agent");
  CHECK(ca[1] == "--cfg");
  CHECK(core::contains(ca[2], "mcp.json"));
  CHECK(ca[4] == "o3");
  CHECK(ca[6] == "strong");
  CHECK(ca[8] == "20261213-orchestrator.jsonl");
  CHECK(core::contains(ca[10], "Serve Karkas run 20261213-orchestrator.jsonl"));

  core::Config codex_cfg;
  codex_cfg.mcp_launch = "codex";
  agents::RunLauncher l_codex(d.path(), codex_cfg);
  auto cx = l_codex.command_for(turn);
  REQUIRE(cx.size() == 12);
  CHECK(cx[0] == "codex");
  CHECK(cx[1] == "exec");
  CHECK(cx[2] == "--full-auto");
  CHECK(cx[3] == "--skip-git-repo-check");  // it starts outside the project, in no git repository (ADR 0076)
  CHECK(cx[4] == "--json");  // its events name the tokens (ADR 0091)
  CHECK(cx[9] == "-m");
  CHECK(cx[10] == "o3");

  core::Config gemini_cfg;
  gemini_cfg.mcp_launch = "gemini";
  turn.model = "gemini-2.5-pro";
  agents::RunLauncher l_gemini(d.path(), gemini_cfg);
  auto gm = l_gemini.command_for(turn);
  REQUIRE(gm.size() == 8);
  CHECK(gm[0] == "gemini");
  CHECK(gm[1] == "-p");
  CHECK(gm[3] == "--yolo");
  CHECK(gm[5] == "stream-json");  // its last line names the tokens (ADR 0091)
  CHECK(gm[6] == "-m");
  CHECK(gm[7] == "gemini-2.5-pro");
}

TEST_CASE("mcp mode: a level pinned to a provider=mcp tier runs through MCP even when [agents] mode is api (ADR 0055)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  core::Config cfg;
  cfg.agents_mode = "api";
  cfg.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  cfg.api_maps.levels[0] = "mcp_agy";
  core::activate_mode(cfg);
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  std::string seen_turn;
  std::thread client([&] {
    agents::McpTurns turns(p.path());
    seen_turn = turns.next("", 20, false);
    auto sp = seen_turn.find(' ');
    auto sp2 = seen_turn.find(' ', sp + 1);
    std::string id = seen_turn.substr(sp + 1, sp2 - sp - 1);
    (void)turns.act(id, "done", R"([{"name":"escalate","input":{"note":"level 0 served via per-tier MCP"}}])", 10);
  });
  auto r = (*e)->task("add a compressor");
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  // The tier's display name is no model; its turns are meant for Antigravity (ADR 0056).
  CHECK(core::contains(seen_turn, "model: tier mcp_agy (MCP client Antigravity)"));
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "level 0 served via per-tier MCP"));
}

TEST_CASE("mcp mode: the turns of a tier bound to a client go only to that client's server (ADR 0056)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  core::Config cfg;
  cfg.agents_mode = "api";
  cfg.models["mcp_agy"] = {"mcp", "", "", "", "auto", "", "agy"};
  cfg.api_maps.levels[0] = "mcp_agy";
  core::activate_mode(cfg);
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  std::string cursor_list;
  std::string cursor_next;
  std::string cursor_by_run;
  std::string agy_turn;
  std::thread clients([&] {
    agents::McpTurns cursor(p.path());
    cursor.set_client("cursor");
    agents::McpTurns agy(p.path());
    agy.set_client("agy");
    // Wait until the orchestrator's turn is in the queue.
    cursor_list = cursor.next("", 20, true);
    cursor_next = cursor.next("", 0, false);
    auto run = llm::McpQueue(p.path() / ".karkas" / "mcp").waiting().front().run;
    cursor_by_run = cursor.next(run, 0, false);
    agy_turn = agy.next("", 5, false);
    auto id = turn_id(agy_turn);
    (void)agy.act(id, "done", R"([{"name":"escalate","input":{"note":"served by Antigravity"}}])", 10);
  });
  auto r = (*e)->task("add a limiter");
  clients.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(core::contains(cursor_list, "for Antigravity"));
  CHECK(core::contains(cursor_list, "not yours, leave it to that client"));
  CHECK(core::contains(cursor_next, "No agent turn for you waits; others wait for Antigravity"));
  CHECK(core::contains(cursor_by_run, "is for Antigravity (tier mcp_agy): leave it to that client"));
  CHECK(agy_turn.starts_with("TURN "));
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by Antigravity"));
}

TEST_CASE("mcp mode: a launcher names its client, and runs an MCP tier without a model on the client's own (ADR 0056)") {
  test::TempDir d{"launch_client"};
  core::Config cfg;
  cfg.mcp_launch = "claude";
  agents::RunLauncher l(d.path(), cfg);
  auto mcp = json::parse(test::read(d.path() / ".karkas" / "mcp" / "launch" / "mcp.json"));
  auto args = mcp["mcpServers"]["karkas"]["args"];
  REQUIRE(args.size() == 6);
  CHECK(args[4] == "--client");
  CHECK(args[5] == "claude");

  llm::McpTurn turn;
  turn.run = "20261214-worker.jsonl";
  turn.tier = "mcp_claude";
  turn.client = "claude";
  auto a = l.command_for(turn);
  CHECK(std::find(a.begin(), a.end(), "--model") == a.end());
  turn.model = "claude-haiku-5-5";
  a = l.command_for(turn);
  auto m = std::find(a.begin(), a.end(), "--model");
  REQUIRE(m != a.end());
  CHECK(*(m + 1) == "claude-haiku-5-5");

  core::Config custom;
  custom.mcp_launch = "custom";
  custom.mcp_launch_template = "x {prompt}";
  agents::RunLauncher lc(d.path(), custom);
  auto mc = json::parse(test::read(d.path() / ".karkas" / "mcp" / "launch" / "mcp.json"));
  CHECK(mc["mcpServers"]["karkas"]["args"].size() == 4);  // no client: a custom command serves every turn

  // Antigravity's headless command (ADR 0076).
  core::Config agy_cfg;
  agy_cfg.mcp_launch = "agy";
  agents::RunLauncher lagy(d.path(), agy_cfg);
  turn.client = "agy";
  turn.tier = "mcp_agy";
  turn.model.clear();
  auto aa = lagy.command_for(turn);
  REQUIRE(aa.size() == 7);
  CHECK(aa[0] == "agy");
  CHECK(aa[1] == "-p");
  CHECK(aa[3] == "--dangerously-skip-permissions");
  CHECK(aa[4] == "--disable-slash-commands");
  CHECK(aa[5] == "--output-format");  // its result names the tokens (ADR 0090)
  CHECK(aa[6] == "json");
}

TEST_CASE("mcp mode: sessions start outside the project, where each client finds a karkas server only for the agents' turns (ADR 0076)") {
  test::TempDir d{"launch_where"};
  core::Config cfg;
  cfg.mcp_launch = "auto";
  agents::RunLauncher l(d.path(), cfg, false, std::vector<std::string>{"opencode", "qwen", "gemini", "agy"});
  const auto work = l.workdir();
  CHECK_FALSE(work.string().starts_with(d.path().string()));  // no AGENTS.md of the project, no file of it to edit
  // Gemini CLI and Qwen Code read .gemini/ and .qwen/settings.json of the folder they start in, OpenCode its
  // opencode.json: there karkas serves only the agents' turns meant for that client.
  for (const auto& [rel, client] : std::vector<std::pair<std::string, std::string>>{{".gemini/settings.json", "gemini"},
                                                                                       {".qwen/settings.json", "qwen"}}) {
    auto j = json::parse(test::read(work / rel));
    auto args = j["mcpServers"]["karkas"]["args"].dump();
    CHECK_MESSAGE(core::contains(args, "\"--only-agent\",\"--client\",\"" + client + "\""), args);
    CHECK(core::contains(args, json(d.path().string()).dump()));
  }
  auto oc = json::parse(test::read(work / "opencode.json"));
  CHECK(oc["mcp"]["karkas"]["type"] == "local");
  CHECK(core::contains(oc["mcp"]["karkas"]["command"].dump(), "\"--only-agent\",\"--client\",\"opencode\""));

  // Each turn gets its own client; a turn meant for any client the first ready one; Cursor's nobody here.
  llm::McpTurn turn;
  turn.run = "R.jsonl";
  turn.client = "agy";
  CHECK(l.client_for(turn) == "agy");
  turn.client.clear();
  CHECK(l.client_for(turn) == "opencode");
  turn.client = "cursor";
  CHECK(l.client_for(turn).empty());
  CHECK(l.command_for(turn).empty());
  turn.client = "claude";
  CHECK(l.client_for(turn).empty());
  // A session without Claude Code's tool flags is told to use only the two tools of its run.
  turn.client = "agy";
  auto aa = l.command_for(turn);
  REQUIRE(aa.size() > 2);
  CHECK(core::contains(aa[2], "Use only kk_agent_next and kk_agent_act"));

  // Codex reads the server from -c: its own config may name karkas for the whole project.
  core::Config codex_cfg;
  codex_cfg.mcp_launch = "codex";
  agents::RunLauncher lx(d.path(), codex_cfg);
  turn.client.clear();
  auto cx = lx.command_for(turn);
  REQUIRE(cx.size() > 8);
  CHECK(cx[5] == "-c");
  CHECK(cx[6].starts_with("mcp_servers.karkas.command="));
  CHECK(cx[7] == "-c");
  CHECK(cx[8].starts_with("mcp_servers.karkas.args=["));
  CHECK_MESSAGE(core::contains(cx[8], "\"--only-agent\",\"--client\",\"codex\""), cx[8]);
}

TEST_CASE("mcp mode: an API tier's model goes only to the client of its vendor, the others run their own (ADR 0076)") {
  test::TempDir d{"launch_model"};
  core::Config cfg;
  core::ModelTier deepseek;
  deepseek.provider = "openai_compat";
  deepseek.model = "deepseek-chat";
  deepseek.base_url = "https://api.deepseek.com/v1";
  core::ModelTier openai;
  openai.provider = "openai_compat";
  openai.model = "gpt-5.5";
  openai.base_url = "https://api.openai.com/v1";
  core::ModelTier opus;
  opus.provider = "anthropic";
  opus.model = "claude-opus-5-5";
  cfg.models = {{"cheap", deepseek}, {"medium", openai}, {"strong", opus}};
  auto model_of = [&](const std::string& launch, const std::string& tier,
                      std::optional<std::vector<std::string>> ready = std::nullopt) -> std::string {
    auto c = cfg;
    c.mcp_launch = launch;
    c.mcp_launch_template = "my-agent --model {model} {prompt}";
    agents::RunLauncher l(d.path(), c, false, std::move(ready));
    llm::McpTurn turn;
    turn.run = "R.jsonl";
    turn.tier = tier;
    turn.model = c.models[tier].model;
    auto a = l.command_for(turn);
    for (std::size_t i = 0; i + 1 < a.size(); ++i) {
      if (a[i] == "--model" || a[i] == "-m") return a[i + 1];
    }
    return {};
  };
  CHECK(model_of("agy", "cheap").empty());  // `agy --model deepseek-chat` would not start
  CHECK(model_of("codex", "cheap").empty());
  CHECK(model_of("codex", "medium") == "gpt-5.5");
  CHECK(model_of("claude", "medium").empty());
  CHECK(model_of("claude", "strong") == "claude-opus-5-5");
  CHECK(model_of("auto", "strong", std::vector<std::string>{"claude"}) == "claude-opus-5-5");
  CHECK(model_of("auto", "strong", std::vector<std::string>{"agy"}).empty());
  CHECK(model_of("custom", "cheap") == "deepseek-chat");  // a command of the user's takes the tier's model as it is
}

TEST_CASE("mcp mode: the last line a failed session wrote says why it failed (ADR 0076)") {
  // OpenCode's stderr when its default model is gone: colours, a status line, then the error.
  CHECK(agents::RunLauncher::error_line("\x1b[0m\n> build · seaglass-alpha-free\n\x1b[91m\x1b[1mError: \x1b[0mModel "
                                        "seaglass-alpha-free has been deprecated.\n\x1b[0m\n") ==
        "Error: Model seaglass-alpha-free has been deprecated.");
  CHECK(agents::RunLauncher::error_line("").empty());
  CHECK(agents::RunLauncher::error_line("\n  \n").empty());
  CHECK(agents::RunLauncher::error_line(std::string(500, 'x')).size() <= 200);
}

TEST_CASE("mcp mode: the limit of a client's subscription is told apart from other failures (ADR 0083)") {
  // Antigravity on the platformer (Test_game, T-0006): the quota of the plan ran out in the middle of a run.
  CHECK(agents::RunLauncher::quota_reached(
            R"(AGY_ERROR: {"short_error":"RESOURCE_EXHAUSTED (code 429): Individual quota reached. Please upgrade your subscription to increase your limits. Resets in 2h1m39s.","status":"RESOURCE_EXHAUSTED","erro...)") ==
        "RESOURCE_EXHAUSTED (code 429): Individual quota reached. Please upgrade your subscription to increase your limits. Resets in 2h1m39s.");
  CHECK(agents::RunLauncher::quota_reached("Error: 429 Too Many Requests") == "Error: 429 Too Many Requests");
  CHECK_FALSE(agents::RunLauncher::quota_reached("Error: Rate limit exceeded, retry later").empty());
  CHECK(agents::RunLauncher::quota_reached("Error: Model seaglass-alpha-free has been deprecated.").empty());
  CHECK(agents::RunLauncher::quota_reached("").empty());
}

TEST_CASE("mcp mode: when a quota comes back, as its client says it (ADR 0085)") {
  CHECK(agents::RunLauncher::quota_reset_s("Individual quota reached. Resets in 2h1m39s.") == 2 * 3600 + 60 + 39);
  CHECK(agents::RunLauncher::quota_reset_s("limit reached, resets in 45m") == 45 * 60);
  CHECK(agents::RunLauncher::quota_reset_s("Rate limit exceeded. Please try again in 20s") == 20);
  CHECK(agents::RunLauncher::quota_reset_s("Please retry after 3 minutes") == 180);
  CHECK(agents::RunLauncher::quota_reset_s("retry in 1 day 2 hours") == 26 * 3600);
  CHECK(agents::RunLauncher::quota_reset_s("Please retry in 28.5s.") == 29);
  CHECK(agents::RunLauncher::quota_reset_s("429 Too Many Requests") == 0);  // not said
  CHECK(agents::RunLauncher::quota_reset_s("resets 11:50pm (Asia/Bishkek)") == 0);
  CHECK(agents::RunLauncher::quota_reset_s("") == 0);
}

TEST_CASE("mcp mode: a limit that names a time of the day is waited for until then (ADR 0086)") {
  std::tm day{};
  day.tm_year = 2026 - 1900;
  day.tm_mon = 11;
  day.tm_mday = 18;
  day.tm_hour = 19;
  day.tm_min = 15;
  day.tm_isdst = -1;
  const auto now = static_cast<std::int64_t>(std::mktime(&day));
  auto in = [&](const char* text) { return agents::RunLauncher::clock_reset_s(text, now); };
  CHECK(in("You've hit your 5-hour limit · resets 8:20pm (Asia/Bishkek) · out of usage credits") == 65 * 60);
  CHECK(in("resets 8pm") == 45 * 60);
  CHECK(in("resets at 20:30") == 75 * 60);
  CHECK(in("resets 12:15am") == 5 * 3600);          // tomorrow
  CHECK(in("resets 7:15pm") == 24 * 3600);          // this minute has begun: the next one
  CHECK(in("You've hit your weekly limit · resets Dec 21, 9am (Asia/Bishkek)") == 2 * 86400 + 13 * 3600 + 45 * 60);
  CHECK(in("resets Jan 2 at 9am") == 14 * 86400 + 13 * 3600 + 45 * 60);  // of the next year
  CHECK(in("Resets in 2h1m39s") == 0);
  CHECK(in("resets 25:70") == 0);
  CHECK(in("resets soon") == 0);
  CHECK(in("") == 0);
  // Claude's sessions: the pause ends with the limit; a far one is looked at again before (an upgrade ends it early).
  CHECK(agents::RunLauncher::limit_pause_s("resets 7:20pm", now) == 5 * 60 + agents::RunLauncher::quota_margin_s);
  CHECK(agents::RunLauncher::limit_pause_s("resets 8:20pm", now) == agents::RunLauncher::limit_check_s);
  CHECK(agents::RunLauncher::limit_pause_s("You've hit your limit", now) == agents::RunLauncher::limit_retry_s);
}

TEST_CASE("mcp mode: an error of several lines is told by its first one (ADR 0086)") {
  CHECK(agents::RunLauncher::answer_of(
            R"({"type":"result","is_error":true,"result":"API Error: the safeguards flagged this message.\n\nStart a new session.\n\nMessage ID: msg_01"})") ==
        "API Error: the safeguards flagged this message.");
  CHECK(agents::RunLauncher::answer_of(R"({"type":"result","is_error":false,"result":"I looked.\nThe tools are not available."})") ==
        "The tools are not available.");
  CHECK(agents::RunLauncher::answer_of("plain").empty());
}

TEST_CASE("mcp mode: a pause holds the client it is about, not another one (ADR 0085)") {
  test::TempDir d;
  llm::McpQueue q(d.path());
  CHECK(q.paused_until() == 0);
  q.pause_until(500, "agy");
  q.pause_until(300, "opencode");
  CHECK(q.paused_until("agy") == 500);
  CHECK(q.paused_until("opencode") == 300);
  CHECK(q.paused_until("claude") == 0);
  CHECK(q.paused_until() == 500);  // of any client: a turn bound to none waits with them
  q.pause_until(0, "agy");
  CHECK(q.paused_until("agy") == 0);
  CHECK(q.paused_until() == 300);
}

TEST_CASE("mcp mode: the time a turn waits for a quota is no time of its run (ADR 0085)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  test::ScriptedModel model;
  auto cfg = test::test_config();
  cfg.run_timeout_s = 1;
  agents::EngineOptions o;
  o.tests = &tests;
  o.providers = model.factory();
  model.then([](const llm::Request&) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1300));
    auto r = test::tool_response("view", {{"block", "stream"}});
    r.held = std::chrono::milliseconds(1300);
    return r;
  });
  model.tool("escalate", {{"note", "after the quota"}});
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE(e);
  auto r = (*e)->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "after the quota"), test::read(p / ".karkas/tickets/T-0001.ksl"));
}

#ifndef _WIN32  // the stand-in for the client is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: a run waits for the quota of its client and goes on by itself (ADR 0085)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 5;  // shorter than the pause: without it the turn would time out
  cfg.mcp_launch = "claude";
  auto fake = p / "fake-client.sh";
  test::write(fake, R"SH(#!/bin/sh
n=$(cat "$KK_FAKE_OUT/starts" 2>/dev/null || echo 0); n=$((n+1)); echo $n > "$KK_FAKE_OUT/starts"
if [ "$n" = 1 ]; then
  echo 'AGY_ERROR: {"short_error":"RESOURCE_EXHAUSTED (code 429): Individual quota reached. Resets in 7s.","status":"RESOURCE_EXHAUSTED"}' >&2
  exit 3
fi
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
while [ $# -gt 0 ]; do [ "$1" = "--mcp-config" ] && cfg="$2"; shift; done
turns="$(dirname "$(dirname "$cfg")")/turns"
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served after the quota came back"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  const int old_margin = agents::RunLauncher::quota_margin_s;
  agents::RunLauncher::quota_margin_s = 1;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  agents::RunLauncher::quota_margin_s = old_margin;
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(8));
  const auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(core::contains(ticket, "served after the quota came back"), ticket);
  CHECK(test::read(p / "starts") == "2\n");
  CHECK(llm::McpQueue(p / ".karkas/mcp").paused_until() == 0);
}

TEST_CASE("mcp mode: a session that ends on its client's quota stops the run at once and says so, not after mcp_wait_s (ADR 0083)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 120;
  cfg.mcp_launch = "claude";
  auto fake = p / "fake-client.sh";
  test::write(fake, R"SH(#!/bin/sh
n=$(cat "$KK_FAKE_OUT/starts" 2>/dev/null || echo 0); n=$((n+1)); echo $n > "$KK_FAKE_OUT/starts"
echo 'AGY_ERROR: {"short_error":"RESOURCE_EXHAUSTED (code 429): Individual quota reached. Resets in 9h1m39s.","status":"RESOURCE_EXHAUSTED"}' >&2
exit 3
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(30));  // at once, not after mcp_wait_s
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(test::read(p / "starts") == "1\n");  // a quota does not come back in a second: no second start
  auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(core::contains(ticket, "Individual quota reached"), ticket);
  CHECK_MESSAGE(core::contains(ticket, "Who works where"), ticket);
  CHECK(llm::McpQueue(p / ".karkas/mcp").waiting().empty());  // nothing left for another client to take
  // Continue before the limit resets starts no session: it says when the quota is back (ADR 0085).
  t0 = std::chrono::steady_clock::now();
  r = (*e)->run_ticket("T-0001", true);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(30));
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(test::read(p / "starts") == "1\n");
  ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(core::contains(ticket, "has no quota until"), ticket);
  CHECK_MESSAGE(core::contains(ticket, ".karkas/mcp/paused/claude"), ticket);  // the way out when it is back earlier
}
#endif

#ifndef _WIN32  // the stand-in for gemini is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: a Gemini CLI session serves its run from a folder outside the project (ADR 0076)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 60;
  cfg.mcp_launch = "gemini";
  // A stand-in for gemini: it notes where it runs and the karkas server it finds there, then answers the turn.
  auto fake = p / "fake-gemini.sh";
  test::write(fake, R"SH(#!/bin/sh
pwd > "$KK_FAKE_OUT/cwd"
[ -r /proc/$$/environ ] && tr '\0' '\n' < /proc/$$/environ | grep '^PWD=' > "$KK_FAKE_OUT/pwd_env"
cat .gemini/settings.json > "$KK_FAKE_OUT/settings" 2>/dev/null
printf '%s\n' "$@" > "$KK_FAKE_OUT/args"
run=$(printf '%s' "$2" | sed -n 's/^Serve Karkas run \([^ ]*\) to its end.*/\1/p')
stem=${run%.jsonl}
turns="$KK_FAKE_OUT/.karkas/mcp/turns"
i=0
while [ ! -f "$turns/$stem-001.req.json" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
printf '%s' '{"text":"","calls":[{"name":"escalate","input":{"note":"served by the stand-in gemini"}}]}' > "$turns/$stem-001.tmp"
mv "$turns/$stem-001.tmp" "$turns/$stem-001.resp.json"
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  ::setenv("KK_FAKE_OUT", p.path().string().c_str(), 1);
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto r = (*e)->task("the ring can be reset");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(core::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by the stand-in gemini"));
  const std::string cwd(core::trim(test::read(p / "cwd")));
  CHECK_FALSE(cwd.empty());
  CHECK_FALSE(cwd.starts_with(std::filesystem::weakly_canonical(p.path()).string()));
  // PWD names that folder too: OpenCode takes its project from PWD, not from the folder it was started in.
  if (std::filesystem::exists(p / "pwd_env")) CHECK(core::trim(test::read(p / "pwd_env")) == "PWD=" + cwd);
  CHECK(core::contains(test::read(p / "settings"), "\"--only-agent\""));
  CHECK_FALSE(core::contains(test::read(p / "args"), "m-strong"));  // an Anthropic tier's model is not Gemini's
}
#endif

#ifndef _WIN32  // setenv
TEST_CASE("mcp mode: a session's PWD is the folder it starts in, not the one of the program that starts it (ADR 0076)") {
  // `opencode run` changes to $PWD before it reads its config: with the PWD of karkas-gui (a folder inside another
  // project) it served that project's karkas and the run's turn waited forever.
  ::setenv("PWD", "/somewhere/else", 1);
  ::setenv("OLDPWD", "/before", 1);
  auto env = agents::RunLauncher::session_environment("/tmp/karkas-launch/proj-1");
  CHECK(std::count(env.begin(), env.end(), std::string("PWD=/tmp/karkas-launch/proj-1")) == 1);
  CHECK(std::none_of(env.begin(), env.end(), [](const std::string& v) { return v == "PWD=/somewhere/else" || v.starts_with("OLDPWD="); }));
  CHECK(std::count_if(env.begin(), env.end(), [](const std::string& v) { return v.starts_with("PWD="); }) == 1);
}
#endif

namespace {
// A stand-in for a client's command line that runs on Linux and Windows alike.
std::filesystem::path stand_in(const std::filesystem::path& stem, const std::string& sh, const std::string& cmd) {
#ifdef _WIN32
  (void)sh;
  auto p = stem;
  p += ".cmd";
  test::write(p, core::replace_all("@echo off\n" + cmd, "\n", "\r\n"));
#else
  (void)cmd;
  auto p = stem;
  p += ".sh";
  test::write(p, "#!/bin/sh\n" + sh);
  std::filesystem::permissions(p, std::filesystem::perms::owner_all);
#endif
  return p;
}

llm::McpTurn waiting_turn(int seq) {
  llm::McpTurn t;
  t.id = "R-00" + std::to_string(seq);
  t.run = "R.jsonl";
  t.role = "worker";
  t.tier = "strong";
  t.seq = seq;
  t.ts = core::unix_now() - 10;  // past the moment a client has to take it by itself
  return t;
}
}  // namespace

TEST_CASE("mcp mode: a client that ends without an error and answers nothing stops the run at once and says why (ADR 0084)") {
  // Antigravity with a karkas entry that could not start: it said the tools are not there, ended with 0, twice, and the
  // turn waited for half an hour.
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 300;
  cfg.mcp_launch = "agy";
  cfg.mcp_launch_command = stand_in(p / "fake-agy", "echo x >> \"$KK_FAKE_OUT/starts\"\necho 'The tools kk_agent_next and kk_agent_act are not available.'\nexit 0\n",
                                    "echo x>>\"%KK_FAKE_OUT%\\starts\"\necho The tools kk_agent_next and kk_agent_act are not available.\nexit /b 0\n")
                               .string();
  core::set_env("KK_FAKE_OUT", p.path().string());
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  const auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60));  // not after mcp_wait_s
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto starts = test::read(p / "starts");
  CHECK(std::count(starts.begin(), starts.end(), 'x') == 2);
  const auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(core::contains(ticket, "Antigravity was started twice"), ticket);
  CHECK_MESSAGE(core::contains(ticket, "kk_agent_act are not available"), ticket);
  CHECK(llm::McpQueue(p / ".karkas/mcp").waiting().empty());
}

TEST_CASE("mcp mode: a client that cannot be started stops the run with the reason (ADR 0084)") {
  test::TempDir d{"launch_none"};
  const llm::McpQueue q(d.path() / ".karkas" / "mcp");
  REQUIRE(q.put(waiting_turn(1), "{}"));
  core::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "kk-no-such-client {run}";
  agents::RunLauncher l(d.path(), cfg);
  l.start();
  for (int i = 0; i < 150 && !q.failure("R-001"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  l.stop();
  const auto why = q.failure("R-001").value_or("");
  CHECK_MESSAGE(core::contains(why, "was started twice"), why);
  CHECK_MESSAGE(core::contains(why, "kk-no-such-client"), why);
}

TEST_CASE("mcp mode: a session that answered turns before it ended is followed by another, however often (ADR 0084)") {
  test::TempDir d{"launch_more"};
  const llm::McpQueue q(d.path() / ".karkas" / "mcp");
  // It answers one turn (the first time R-001, then R-002, ...) and ends, as a client on a small context does.
  const auto fake = stand_in(d / "fake-one",
                             "n=$(cat \"$KK_FAKE_OUT/n\" 2>/dev/null || echo 1)\necho $((n+1)) > \"$KK_FAKE_OUT/n\"\n"
                             "echo '{}' > \"$KK_FAKE_OUT/.karkas/mcp/turns/R-00$n.resp.json\"\n",
                             "set n=1\nif exist \"%KK_FAKE_OUT%\\n\" set /p n=<\"%KK_FAKE_OUT%\\n\"\nset /a next=n+1\n"
                             ">\"%KK_FAKE_OUT%\\n\" echo %next%\n"
                             ">\"%KK_FAKE_OUT%\\.karkas\\mcp\\turns\\R-00%n%.resp.json\" echo {}\nexit /b 0\n");
  core::set_env("KK_FAKE_OUT", d.path().string());
  core::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
  agents::RunLauncher l(d.path(), cfg);
  l.start();
  for (int seq = 1; seq <= 4; ++seq) {
    const auto t = waiting_turn(seq);
    REQUIRE(q.put(t, "{}"));
    for (int i = 0; i < 150 && !q.response(t.id); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK_MESSAGE(q.response(t.id), t.id);
    CHECK_FALSE(q.failure(t.id));
    q.remove(t.id);
  }
  l.stop();
}

TEST_CASE("mcp mode: a Claude session without a connection, and the first line of its error (ADR 0086)") {
  const std::string lost =
      R"J({"type":"result","subtype":"success","is_error":true,"api_error":"connection_failed","result":"API Error: Can't reach the API server — check your internet or DNS (EAI_AGAIN)"})J";
  CHECK(agents::RunLauncher::connection_failed(lost) == "API Error: Can't reach the API server — check your internet or DNS (EAI_AGAIN)");
  CHECK(agents::RunLauncher::connection_failed(R"({"type":"result","is_error":true,"result":"API Error: getaddrinfo ENOTFOUND api.anthropic.com"})") ==
        "API Error: getaddrinfo ENOTFOUND api.anthropic.com");
  // What an agent says of the project's own network code is no lost connection.
  CHECK(agents::RunLauncher::connection_failed(R"({"type":"result","is_error":false,"result":"the test saw ECONNREFUSED"})").empty());
  CHECK(agents::RunLauncher::connection_failed(R"({"type":"result","is_error":true,"api_error":"usage_limit_reached","result":"You've hit your limit"})").empty());
  CHECK(agents::RunLauncher::connection_failed("not json").empty());

  // The lost connection comes on stdout with exit 1 and nothing on stderr: the tries are spread and do not count.
  test::TempDir d{"launch_net_claude"};
  const llm::McpQueue q(d.path() / ".karkas" / "mcp");
  REQUIRE(q.put(waiting_turn(1), "{}"));
  test::write(d / "lost.json", lost + "\n");
  const auto fake = stand_in(d / "fake-net", "echo x >> \"$KK_FAKE_OUT/starts\"\ncat \"$KK_FAKE_OUT/lost.json\"\nexit 1\n",
                             "echo x>>\"%KK_FAKE_OUT%\\starts\"\ntype \"%KK_FAKE_OUT%\\lost.json\"\nexit /b 1\n");
  core::set_env("KK_FAKE_OUT", d.path().string());
  core::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
  const int wait = std::exchange(agents::RunLauncher::network_wait_s, 1);
  const int tries = std::exchange(agents::RunLauncher::network_tries, 2);
  {
    agents::RunLauncher l(d.path(), cfg);
    l.start();
    for (int i = 0; i < 300 && !q.failure("R-001"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    l.stop();
  }
  agents::RunLauncher::network_wait_s = wait;
  agents::RunLauncher::network_tries = tries;
  const auto why = q.failure("R-001").value_or("");
  CHECK_MESSAGE(core::contains(why, "has no connection to its server: \"API Error: Can't reach the API server"), why);
}

TEST_CASE("mcp mode: a client without a connection is tried again after a while, then the run says so (ADR 0084)") {
  // Antigravity when the network went away: the first session says it, the next one fails with other words at once.
  const std::string first = "error: There was a network issue connecting to the server, please try again.";
  const std::string line = R"(AGY_ERROR: {"short_error":"Post \"https://x/v1\": dial tcp: lookup x: no such host","retryable":true})";
  CHECK(agents::RunLauncher::network_lost(first + "\n" + line) == first);
  CHECK(agents::RunLauncher::network_lost(line) == "Post \"https://x/v1\": dial tcp: lookup x: no such host");
  CHECK(agents::RunLauncher::network_lost("Error: Model x is deprecated.").empty());

  test::TempDir d{"launch_net"};
  const llm::McpQueue q(d.path() / ".karkas" / "mcp");
  REQUIRE(q.put(waiting_turn(1), "{}"));
  const auto fake = stand_in(d / "fake-net",
                             "echo x >> \"$KK_FAKE_OUT/starts\"\nif [ -e \"$KK_FAKE_OUT/cut\" ]; then echo 'error: no valid model' >&2; exit 3; fi\n"
                             "touch \"$KK_FAKE_OUT/cut\"\necho 'error: There was a network issue' >&2\nexit 3\n",
                             "echo x>>\"%KK_FAKE_OUT%\\starts\"\nif exist \"%KK_FAKE_OUT%\\cut\" (echo error: no valid model>&2& exit /b 3)\n"
                             "echo cut>\"%KK_FAKE_OUT%\\cut\"\necho error: There was a network issue>&2\nexit /b 3\n");
  core::set_env("KK_FAKE_OUT", d.path().string());
  core::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
  const int wait = std::exchange(agents::RunLauncher::network_wait_s, 1);
  const int tries = std::exchange(agents::RunLauncher::network_tries, 2);
  {
    agents::RunLauncher l(d.path(), cfg);
    l.start();
    for (int i = 0; i < 300 && !q.failure("R-001"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    l.stop();
  }
  agents::RunLauncher::network_wait_s = wait;
  agents::RunLauncher::network_tries = tries;
  const auto why = q.failure("R-001").value_or("");
  CHECK_MESSAGE(core::contains(why, "has no connection to its server: \"error: There was a network issue\" (4 tries)"), why);
  const auto starts = test::read(d / "starts");
  CHECK(std::count(starts.begin(), starts.end(), 'x') == 4);  // two that did not count, then the two of every run
}

TEST_CASE("mcp mode: a client found outside PATH has its own folder first on PATH (ADR 0084)") {
  test::TempDir d{"launch_path"};
  const auto env = agents::RunLauncher::session_environment({}, d.path());
  int paths = 0;
  for (const auto& kv : env) {
    if (!core::to_lower(kv).starts_with("path=")) continue;
    ++paths;
    CHECK_MESSAGE(kv.substr(5).starts_with(d.path().string() + core::path_list_separator()), kv);
  }
  CHECK(paths == 1);
}
