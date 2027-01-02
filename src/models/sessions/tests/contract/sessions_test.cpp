#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/launcher.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/models/mcp_turns.hpp"
#include "kk/models/session_report.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/stand_in.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;
using namespace kk::test;

namespace {

models::McpTurn waiting_turn(int seq) {
  models::McpTurn t;
  t.id = "R-00" + std::to_string(seq);
  t.run = "R.jsonl";
  t.role = "worker";
  t.tier = "strong";
  t.seq = seq;
  t.ts = base::unix_now() - 10;  // past the moment a client has to take it by itself
  return t;
}

}  // namespace

TEST_CASE("mcp mode: a turn longer than a client shows loses its middle, never its rules or its task (ADR 0085)") {
  test::TempDir d;
  models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn t;
  t.id = "A-001";
  t.run = "A.jsonl";
  t.ticket = "T-0001";
  t.role = "worker";
  t.block = "game";
  t.tier = "cheap";
  t.seq = 1;
  t.ts = base::unix_now();
  const std::string big = "the card\n" + std::string(30000, 'a') + "\n" + std::string(60000, 'b') + "\nthe task: jump higher";
  REQUIRE(q.put(t, json{{"id", "A-001"}, {"system", "the rules"}, {"tools", json::array()}, {"messages", {{{"role", "user"}, {"content", {{{"type", "text"}, {"text", big}}}}}}}}.dump()));
  auto text = models::McpTurns(d.path()).next("A.jsonl", 1, false);
  CHECK_MESSAGE(text.size() < 50000, text.size());
  CHECK(base::contains(text, "the rules"));
  CHECK(base::contains(text, "the card"));
  CHECK(base::contains(text, "the task: jump higher"));
  CHECK(base::contains(text, "characters are left out here"));
}

TEST_CASE("mcp mode: a list wait ends as soon as the tickets this server started have ended (ADR 0029)") {
  test::TempDir d;
  models::McpTurns turns(d.path());
  std::atomic<int> running{1};
  turns.tickets_running = [&] { return running.load(); };
  turns.tickets_status = [&] { return running ? std::string("T-0001: its agents are working.\n") : std::string("T-0001: ended — done.\n  fact   b done: x\n"); };

  // Still running: the wait runs out (1 s) and says nobody waits.
  auto t0 = std::chrono::steady_clock::now();
  auto text = turns.next("", 1, true);
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(900));
  CHECK(base::contains(text, "No agent turn waits."));
  CHECK(base::contains(text, "its agents are working"));

  // Ended while the client waits: the wait of 30 s ends at once, with the result.
  std::thread end_it([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    running = 0;
  });
  t0 = std::chrono::steady_clock::now();
  text = turns.next("", 30, true);
  end_it.join();
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  CHECK(base::contains(text, "have ended"));
  CHECK(base::contains(text, "T-0001: ended — done."));
  CHECK(base::contains(text, "fact   b done: x"));

  // A server that started nothing keeps waiting for turns of other processes.
  turns.tickets_running = [] { return -1; };
  t0 = std::chrono::steady_clock::now();
  text = turns.next("", 1, true);
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(900));
}

TEST_CASE("mcp mode: an ended ticket's result is shown whole once, then as one line (bugs.txt 25)") {
  test::TempDir d;
  project::TicketStore store(d.path());
  auto t = store.create(project::TicketKind::Feature, "human", "a row of three profiles", {});
  REQUIRE(t);
  project::TrailEntry fact;
  fact.type = project::TrailEntry::Type::Fact;
  fact.text = "b done: one row";
  REQUIRE(store.append(t->id, fact));
  REQUIRE(store.add_result(t->id, {{"status", "done", {}, 0}, {"fix", "b: one row of three cells", {}, 0}}));
  std::map<std::string, bool> reported;
  // First time: the result the client reports from (ADR 0029).
  auto first = models::ended_ticket_text(d.path(), t->id, 0, "log", reported[t->id]);
  CHECK(base::contains(first, t->id + ": ended"));
  CHECK(base::contains(first, "fact   b done: one row"));
  CHECK(base::contains(first, "fix    b: one row of three cells"));
  CHECK_FALSE(base::contains(first, "/clear"));  // not closed: the work on it goes on in this chat
  CHECK(reported[t->id]);
  // Every later status line: one line, the result is not repeated into the client's context.
  auto again = models::ended_ticket_text(d.path(), t->id, 0, "log", reported[t->id]);
  CHECK(base::contains(again, t->id + ": ended"));
  CHECK_FALSE(base::contains(again, "fact"));
  CHECK_FALSE(base::contains(again, "one row of three cells"));
  CHECK(base::contains(again, "(status done)"));
  CHECK(std::count(again.begin(), again.end(), '\n') == 1);
  CHECK(base::contains(again, "kk_ticket_view"));
  // Closed: a border where the client's chat may be cleared (ADR 0087).
  REQUIRE(store.set_status(t->id, project::TicketStatus::Closed));
  bool told = false;
  CHECK(base::contains(models::ended_ticket_text(d.path(), t->id, 0, "log", told), "/clear"));
  CHECK_FALSE(base::contains(models::ended_ticket_text(d.path(), t->id, 0, "log", told), "/clear"));
}

TEST_CASE("mcp mode: a wait for a run that has ended returns at once, not when wait_s runs out (ADR 0029)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / "r1.jsonl",
                           R"({"type":"run_start","ticket":"T-0001","role":"worker","block":"b"})" "\n"
                           R"({"type":"run_end","outcome":"done"})" "\n"));
  models::McpTurns turns(d.path());
  auto t0 = std::chrono::steady_clock::now();
  auto text = turns.next("r1.jsonl", 30, false);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  CHECK(base::contains(text, "Run r1.jsonl ended: done."));
}

TEST_CASE("mcp mode: a wait for a run this project does not have returns at once and says so") {
  // A session that reached the karkas server of another project (OpenCode took its project from the PWD of
  // karkas-gui) asked for its run there: the answer was "no turn waits yet, call again", forever.
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  models::McpTurns turns(d.path());
  auto t0 = std::chrono::steady_clock::now();
  auto text = turns.next("20261217-132121-285-architect-root.jsonl", 30, false);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
  CHECK_MESSAGE(base::contains(text, "No run 20261217-132121-285-architect-root.jsonl in this project (" + d.path().string() + ")"), text);
  CHECK(base::contains(text, "another project"));
}

TEST_CASE("mcp mode: the end of a run names the next run of its ticket and its subagent, never the ticket's result (token-cost-notes 3)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  project::TicketStore store(d.path());
  auto t = store.create(project::TicketKind::Feature, "human", "the script starts at 2", {}, "");
  REQUIRE(t);
  REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / "A.jsonl",
                           R"({"type":"run_start","ticket":"T-0001","role":"orchestrator","block":"b"})" "\n"
                           R"({"type":"run_end","outcome":"done"})" "\n"));
  models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn next;
  next.id = "B-001";
  next.run = "B.jsonl";
  next.ticket = "T-0001";
  next.role = "tester";
  next.block = "b";
  next.tier = "cheap";
  next.model = "m-cheap";
  next.subagent = "karkas-cheap";
  next.seq = 1;
  next.ts = base::unix_now();
  REQUIRE(q.put(next, R"({"id":"B-001","system":"test it","tools":[],"messages":[{"role":"user","content":"go"}]})"));
  models::McpTurns turns(d.path());
  int status_calls = 0;
  turns.tickets_status = [&] {
    ++status_calls;
    return std::string("T-0001: ended — closed.\n  fix    the whole result\n");
  };
  // kk_task names the first run, so the main session hands it on without a list.
  CHECK(turns.first_run("T-0001", 1) == "run B.jsonl — T-0001 · tester at b, tier cheap → subagent karkas-cheap");
  auto after = turns.next("A.jsonl", 5, false);
  CHECK_MESSAGE(base::contains(after, "Run A.jsonl ended: done. Next of T-0001: run B.jsonl — T-0001 · tester at b, tier cheap → "
                                      "subagent karkas-cheap. Serve it only if you are karkas-cheap"),
                after);
  CHECK(status_calls == 0);  // the result is the main session's to report, once (bugs.txt 25)
  // The next run taken by another subagent, the ticket closed: nothing is left to serve.
  q.take("B-001");
  REQUIRE(store.set_status("T-0001", project::TicketStatus::Closed));
  auto t0 = std::chrono::steady_clock::now();
  auto ended = turns.next("A.jsonl", 5, false);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3));
  CHECK_MESSAGE(base::contains(ended, "T-0001 has ended (closed): nothing is left to serve"), ended);
  CHECK_FALSE(base::contains(ended, "the whole result"));
}

TEST_CASE("mcp mode: who tests what a run wrote is another session than the one that wrote it (ADR 0100)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  project::TicketStore store(d.path());
  REQUIRE(store.create(project::TicketKind::Bug, "human", "the ring leaves a frame out", {}, ""));
  const auto ran = [&](const std::string& run, const std::string& role) {
    REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / run, R"({"type":"run_start","ticket":"T-0001","role":")" + role + R"(","block":"b"})" "\n"
                                                                  R"({"type":"run_end","outcome":"fixed"})" "\n"));
  };
  models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn next;
  next.id = "T-001";
  next.run = "T.jsonl";
  next.ticket = "T-0001";
  next.role = "tester";
  next.block = "b";
  next.tier = "medium";
  next.model = "m-medium";
  next.subagent = "karkas-medium";
  next.seq = 1;
  next.ts = base::unix_now();
  REQUIRE(q.put(next, R"({"id":"T-001","system":"break it","tools":[],"messages":[{"role":"user","content":"go"}]})"));
  models::McpTurns turns(d.path());
  for (const char* role : {"worker", "builder", "repair", "composer"}) {
    ran("W.jsonl", role);
    const auto text = turns.next("W.jsonl", 1, false);
    CHECK_MESSAGE(base::contains(text, "Next of T-0001: run T.jsonl"), text);
    CHECK_MESSAGE(base::contains(text, "goes to a new subagent of that name and not to you"), text);
    CHECK_FALSE_MESSAGE(base::contains(text, "Serve it"), text);
  }
  ran("O.jsonl", "orchestrator");
  CHECK(base::contains(turns.next("O.jsonl", 1, false), "Serve it only if you are karkas-medium"));
  // A client without subagents has nobody else.
  q.take("T-001");
  next.id = "T-002";
  next.run = "U.jsonl";
  next.subagent = "";
  REQUIRE(q.put(next, R"({"id":"T-002","system":"break it","tools":[],"messages":[{"role":"user","content":"go"}]})"));
  ran("W.jsonl", "worker");
  CHECK(base::contains(turns.next("W.jsonl", 1, false), "Serve it with kk_agent_next"));
}

TEST_CASE("mcp mode: a run Karkas serves itself leaves a nested run to a session of that run's tier (ADR 0029)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / "A.jsonl",
                           R"({"type":"run_start","ticket":"T-0001","role":"orchestrator","block":"root"})" "\n"));
  models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn nested;
  nested.id = "B-001";
  nested.run = "B.jsonl";
  nested.ticket = "T-0001";
  nested.role = "ask";
  nested.block = "game.player";
  nested.tier = "cheap";
  nested.model = "m-cheap";
  nested.seq = 1;
  nested.ts = base::unix_now();
  REQUIRE(q.put(nested, R"({"id":"B-001","system":"answer","tools":[],"messages":[{"role":"user","content":"Question: why?"}]})"));
  models::McpTurns turns(d.path());
  // Served by a client: the client of the parent gets the nested turn, as before.
  auto as_client = turns.next("A.jsonl", 1, false);
  CHECK(base::contains(as_client, "Your run A.jsonl waits for this one"));
  // Served by Karkas: the nested turn stays for a session of its own tier.
  std::filesystem::remove(d.path() / ".karkas" / "mcp" / "turns" / "B-001.taken");
  REQUIRE(base::write_file(models::RunLauncher::marker(d.path(), "A.jsonl"), ""));
  auto launched = turns.next("A.jsonl", 1, false);
  CHECK_FALSE(base::contains(launched, "waits for this one"));
  CHECK(base::contains(launched, "No turn of run A.jsonl waits yet"));
}

TEST_CASE("mcp mode: what a session of any client reported reads like the result of Claude Code (ADR 0090, 0091)") {
  auto tokens = [](const json& j) {
    const auto& u = j["usage"];
    return std::vector<std::int64_t>{u["input_tokens"], u["cache_read_input_tokens"], u["cache_creation_input_tokens"], u["output_tokens"]};
  };
  using Counts = std::vector<std::int64_t>;
  CHECK(models::session_result("Run ended.").empty());
  CHECK(models::session_result("").empty());
  // Claude Code's own line stays as it is.
  const std::string claude = R"({"type":"result","is_error":false,"result":"x","total_cost_usd":0.5,"usage":{"input_tokens":3,"output_tokens":4}})";
  CHECK(models::session_result("{\"type\":\"system\"}\n" + claude + "\n") == claude);

  SUBCASE("Antigravity") {
    auto ok = json::parse(models::session_result(R"({"conversation_id":"c","status":"SUCCESS","response":"ok\n","duration_seconds":1.5,"num_turns":1,"usage":{"input_tokens":10,"output_tokens":2,"cache_read_tokens":3}})"));
    CHECK(ok["is_error"] == false);
    CHECK(models::answer_of(ok.dump()) == "ok");
    CHECK(tokens(ok) == Counts{10, 3, 0, 2});
    CHECK_FALSE(ok.contains("total_cost_usd"));
    auto bad = json::parse(models::session_result(R"({"conversation_id":"","status":"ERROR","response":"","error":"invalid model selection: nope\nAvailable models:\n  x","usage":{"input_tokens":0,"output_tokens":0,"cache_read_tokens":0}})"));
    CHECK(bad["is_error"] == true);
    CHECK(models::answer_of(bad.dump()) == "invalid model selection: nope");
  }
  SUBCASE("Gemini CLI: the input has the cache in it, the total the thinking") {
    auto ok = json::parse(models::session_result(R"({"type":"init","timestamp":"t","session_id":"s","model":"auto"}
{"type":"message","timestamp":"t","role":"assistant","content":"Run ended.","delta":true}
{"type":"result","timestamp":"t","status":"success","stats":{"total_tokens":1500,"input_tokens":1000,"output_tokens":200,"cached":700,"input":300,"duration_ms":42,"tool_calls":3,"models":{"gemini-flash-lite":{"total_tokens":100},"gemini-4-neon":{"total_tokens":1400}}}})"));
    CHECK(tokens(ok) == Counts{300, 700, 0, 500});
    CHECK(ok["model"] == "gemini-4-neon");
    CHECK(ok["duration_ms"] == 42);
    auto bad = models::session_result(R"({"type":"result","timestamp":"t","status":"error","error":{"type":"Error","message":"getaddrinfo ENOTFOUND x"},"stats":{"total_tokens":0,"input_tokens":0,"output_tokens":0,"cached":0}})");
    CHECK(models::connection_failed(bad) == "getaddrinfo ENOTFOUND x");
  }
  SUBCASE("Qwen Code: Claude Code's words, the cache inside the input") {
    auto ok = json::parse(models::session_result(R"({"type":"result","subtype":"success","is_error":false,"duration_ms":9,"num_turns":4,"result":"done","usage":{"input_tokens":1000,"output_tokens":50,"cache_read_input_tokens":600,"total_tokens":1050}})"));
    CHECK(tokens(ok) == Counts{400, 600, 0, 50});
    CHECK(ok["num_turns"] == 4);
    auto bad = models::session_result(R"({"type":"result","subtype":"error_during_execution","is_error":true,"duration_ms":9,"num_turns":1,"usage":{"input_tokens":0,"output_tokens":0},"error":{"message":"429 quota exceeded"}})");
    CHECK(models::answer_of(bad) == "429 quota exceeded");
  }
  SUBCASE("Codex: every turn reports, the cache inside the input") {
    auto ok = json::parse(models::session_result(R"({"type":"thread.started","thread_id":"t"}
{"type":"turn.started"}
{"type":"item.completed","item":{"id":"i","type":"agent_message","text":"Run ended."}}
{"type":"turn.completed","usage":{"input_tokens":1000,"cached_input_tokens":600,"cache_write_input_tokens":100,"output_tokens":80,"reasoning_output_tokens":30}}
{"type":"turn.completed","usage":{"input_tokens":10,"cached_input_tokens":0,"output_tokens":1}})"));
    CHECK(tokens(ok) == Counts{310, 600, 100, 81});
    CHECK(ok["result"] == "Run ended.");
    auto bad = models::session_result("{\"type\":\"turn.started\"}\n{\"type\":\"turn.failed\",\"error\":{\"message\":\"no such model\"}}\n");
    CHECK(models::answer_of(bad) == "no such model");
  }
  SUBCASE("OpenCode: every step reports its tokens and its cost") {  // the lines of opencode 2.2.7
    auto ok = json::parse(models::session_result(R"({"type":"step_start","timestamp":1,"sessionID":"s","part":{"type":"step-start"}}
{"type":"text","timestamp":2,"sessionID":"s","part":{"type":"text","text":"ok"}}
{"type":"step_finish","timestamp":3,"sessionID":"s","part":{"type":"step-finish","reason":"tool-calls","cost":0.25,"tokens":{"input":4015,"output":3,"reasoning":7,"cache":{"read":4736,"write":5}}}}
{"type":"step_finish","timestamp":4,"sessionID":"s","part":{"type":"step-finish","reason":"stop","cost":0.5,"tokens":{"input":1,"output":1,"reasoning":0,"cache":{"read":0,"write":0}}}})"));
    CHECK(tokens(ok) == Counts{4016, 4736, 5, 11});
    CHECK(ok["total_cost_usd"].get<double>() == doctest::Approx(0.75));
    CHECK(ok["result"] == "ok");
    auto bad = models::session_result(R"({"type":"error","timestamp":1,"sessionID":"s","error":{"type":"provider.no-route","message":"Model unavailable: opencode/nope-model"}})");
    CHECK(models::answer_of(bad) == "Model unavailable: opencode/nope-model");
  }
}

TEST_CASE("mcp mode: generalized RunLauncher supports custom template, codex and gemini (ADR 0055)") {
  test::TempDir d{"launch_gen"};
  models::McpTurn turn;
  turn.run = "20261213-orchestrator.jsonl";
  turn.tier = "strong";
  turn.model = "o3";

  project::Config custom_cfg;
  custom_cfg.mcp_launch = "custom";
  custom_cfg.mcp_launch_template = "my-agent --cfg \"{mcp_config}\" --model {model} --tier {tier} --run {run} --prompt \"{prompt}\"";
  models::RunLauncher l_custom(d.path(), custom_cfg);
  auto ca = l_custom.command_for(turn);
  REQUIRE(ca.size() == 11);
  CHECK(ca[0] == "my-agent");
  CHECK(ca[1] == "--cfg");
  CHECK(base::contains(ca[2], "mcp.json"));
  CHECK(ca[4] == "o3");
  CHECK(ca[6] == "strong");
  CHECK(ca[8] == "20261213-orchestrator.jsonl");
  CHECK(base::contains(ca[10], "Serve Karkas run 20261213-orchestrator.jsonl"));

  project::Config codex_cfg;
  codex_cfg.mcp_launch = "codex";
  models::RunLauncher l_codex(d.path(), codex_cfg);
  auto cx = l_codex.command_for(turn);
  REQUIRE(cx.size() == 12);
  CHECK(cx[0] == "codex");
  CHECK(cx[1] == "exec");
  CHECK(cx[2] == "--full-auto");
  CHECK(cx[3] == "--skip-git-repo-check");  // it starts outside the project, in no git repository (ADR 0076)
  CHECK(cx[4] == "--json");  // its events name the tokens (ADR 0091)
  CHECK(cx[9] == "-m");
  CHECK(cx[10] == "o3");

  project::Config gemini_cfg;
  gemini_cfg.mcp_launch = "gemini";
  turn.model = "gemini-2.5-pro";
  models::RunLauncher l_gemini(d.path(), gemini_cfg);
  auto gm = l_gemini.command_for(turn);
  REQUIRE(gm.size() == 8);
  CHECK(gm[0] == "gemini");
  CHECK(gm[1] == "-p");
  CHECK(gm[3] == "--yolo");
  CHECK(gm[5] == "stream-json");  // its last line names the tokens (ADR 0091)
  CHECK(gm[6] == "-m");
  CHECK(gm[7] == "gemini-2.5-pro");
}

TEST_CASE("mcp mode: how much the model thinks goes to each client in its own words (ADR 0109)") {
  test::TempDir d{"launch_effort"};
  const auto command = [&](const std::string& client, const std::string& effort) {
    project::Config cfg;
    cfg.mcp_launch = client;
    cfg.mcp_launch_template = "x {effort}";
    models::McpTurn turn;
    turn.run = "20261226-worker.jsonl";
    turn.effort = effort;
    return base::join(models::RunLauncher(d.path(), cfg).command_for(turn), " ");
  };
  CHECK(base::contains(command("claude", "xhigh"), " --effort xhigh "));
  CHECK(base::contains(command("agy", "high"), " --effort high"));
  CHECK(base::contains(command("codex", "minimal"), " -c model_reasoning_effort=\"minimal\" "));
  CHECK(command("custom", "low") == "x low");
  // A level the client does not know, and a client without such a flag: it starts as before.
  for (const char* c : {"claude", "agy", "codex", "gemini", "qwen", "opencode"}) CHECK(command(c, "enormous") == command(c, ""));
  CHECK(command("claude", "none") == command("claude", ""));
  CHECK(command("codex", "max") == command("codex", ""));
  CHECK(command("gemini", "high") == command("gemini", ""));
}

TEST_CASE("mcp mode: a model whose name says how much it thinks is asked for by that name (ADR 0109)") {
  test::TempDir d{"launch_named_effort"};
  const test::Env data("XDG_DATA_HOME", (d / "data").string());
  test::write(models::known_models_file("agy"), "gemini-4-neon-medium\tGemini Neon (Medium)\ngemini-4-neon-high\tGemini Neon (High)\ngemini-pro\tGemini\n");
  const auto command = [&](const std::string& model, const std::string& effort) {
    project::Config cfg;
    cfg.mcp_launch = "agy";
    models::McpTurn turn;
    turn.run = "20261226-worker.jsonl";
    turn.model = model;
    turn.effort = effort;
    return base::join(models::RunLauncher(d.path(), cfg).command_for(turn), " ");
  };
  CHECK(command("gemini-4-neon-medium", "high").ends_with(" --output-format json --model gemini-4-neon-high"));
  CHECK(command("gemini-4-neon-high", "").ends_with(" --output-format json --model gemini-4-neon-high"));
  CHECK(command("gemini-pro", "high").ends_with(" --effort high --model gemini-pro"));
}

TEST_CASE("mcp mode: a launcher names its client, and runs an MCP tier without a model on the client's own (ADR 0056)") {
  test::TempDir d{"launch_client"};
  project::Config cfg;
  cfg.mcp_launch = "claude";
  models::RunLauncher l(d.path(), cfg);
  auto mcp = json::parse(test::read(d.path() / ".karkas" / "mcp" / "launch" / "mcp.json"));
  auto args = mcp["mcpServers"]["karkas"]["args"];
  REQUIRE(args.size() == 6);
  CHECK(args[4] == "--client");
  CHECK(args[5] == "claude");

  models::McpTurn turn;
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

  project::Config custom;
  custom.mcp_launch = "custom";
  custom.mcp_launch_template = "x {prompt}";
  models::RunLauncher lc(d.path(), custom);
  auto mc = json::parse(test::read(d.path() / ".karkas" / "mcp" / "launch" / "mcp.json"));
  CHECK(mc["mcpServers"]["karkas"]["args"].size() == 4);  // no client: a custom command serves every turn

  // Antigravity's headless command (ADR 0076).
  project::Config agy_cfg;
  agy_cfg.mcp_launch = "agy";
  models::RunLauncher lagy(d.path(), agy_cfg);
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
  project::Config cfg;
  cfg.mcp_launch = "auto";
  models::RunLauncher l(d.path(), cfg, false, std::vector<std::string>{"opencode", "qwen", "gemini", "agy"});
  const auto work = l.workdir();
  CHECK_FALSE(work.string().starts_with(d.path().string()));  // no AGENTS.md of the project, no file of it to edit
  // Gemini CLI and Qwen Code read .gemini/ and .qwen/settings.json of the folder they start in, OpenCode its
  // opencode.json: there karkas serves only the agents' turns meant for that client.
  for (const auto& [rel, client] : std::vector<std::pair<std::string, std::string>>{{".gemini/settings.json", "gemini"},
                                                                                       {".qwen/settings.json", "qwen"}}) {
    auto j = json::parse(test::read(work / rel));
    auto args = j["mcpServers"]["karkas"]["args"].dump();
    CHECK_MESSAGE(base::contains(args, "\"--only-agent\",\"--client\",\"" + client + "\""), args);
    CHECK(base::contains(args, json(d.path().string()).dump()));
  }
  auto oc = json::parse(test::read(work / "opencode.json"));
  CHECK(oc["mcp"]["karkas"]["type"] == "local");
  CHECK(base::contains(oc["mcp"]["karkas"]["command"].dump(), "\"--only-agent\",\"--client\",\"opencode\""));

  // Each turn gets its own client; a turn meant for any client the first ready one; Cursor's nobody here.
  models::McpTurn turn;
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
  CHECK(base::contains(aa[2], "Use only kk_agent_next and kk_agent_act"));

  // Codex reads the server from -c: its own config may name karkas for the whole project.
  project::Config codex_cfg;
  codex_cfg.mcp_launch = "codex";
  models::RunLauncher lx(d.path(), codex_cfg);
  turn.client.clear();
  auto cx = lx.command_for(turn);
  REQUIRE(cx.size() > 8);
  CHECK(cx[5] == "-c");
  CHECK(cx[6].starts_with("mcp_servers.karkas.command="));
  CHECK(cx[7] == "-c");
  CHECK(cx[8].starts_with("mcp_servers.karkas.args=["));
  CHECK_MESSAGE(base::contains(cx[8], "\"--only-agent\",\"--client\",\"codex\""), cx[8]);
}

#ifndef _WIN32  // a name is made of letters there, not of bytes
TEST_CASE("mcp mode: a byte that is no UTF-8 in the name of the project or in what a turn holds ends nothing (T-0035)") {
  test::TempDir d{"launch_bytes"};
  const auto proj = d.path() / "caf\xe9";
  std::error_code ec;
  if (std::filesystem::create_directories(proj, ec)) {
    project::Config cfg;
    cfg.mcp_launch = "auto";
    const models::RunLauncher l(proj, cfg, false, std::vector<std::string>{"opencode", "codex"});
    // What a client reads could name only another folder: none is started.
    CHECK_FALSE(std::filesystem::exists(l.workdir() / "opencode.json", ec));
    auto t = waiting_turn(1);
    for (const auto* client : {"codex", "opencode"}) {
      t.client = client;
      CHECK(l.command_for(t).empty());
    }
  }
}
#endif

TEST_CASE("mcp mode: an API tier's model goes only to the client of its vendor, the others run their own (ADR 0076)") {
  test::TempDir d{"launch_model"};
  project::Config cfg;
  project::ModelTier deepseek;
  deepseek.provider = "openai_compat";
  deepseek.model = "deepseek-chat";
  deepseek.base_url = "https://api.deepseek.com/v1";
  project::ModelTier openai;
  openai.provider = "openai_compat";
  openai.model = "gpt-5.5";
  openai.base_url = "https://api.openai.com/v1";
  project::ModelTier opus;
  opus.provider = "anthropic";
  opus.model = "claude-opus-5-5";
  cfg.models = {{"cheap", deepseek}, {"medium", openai}, {"strong", opus}};
  auto model_of = [&](const std::string& launch, const std::string& tier,
                      std::optional<std::vector<std::string>> ready = std::nullopt) -> std::string {
    auto c = cfg;
    c.mcp_launch = launch;
    c.mcp_launch_template = "my-agent --model {model} {prompt}";
    models::RunLauncher l(d.path(), c, false, std::move(ready));
    models::McpTurn turn;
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
  CHECK(models::error_line("\x1b[0m\n> build · seaglass-alpha-free\n\x1b[91m\x1b[1mError: \x1b[0mModel "
                                        "seaglass-alpha-free has been deprecated.\n\x1b[0m\n") ==
        "Error: Model seaglass-alpha-free has been deprecated.");
  CHECK(models::error_line("").empty());
  CHECK(models::error_line("\n  \n").empty());
  CHECK(models::error_line(std::string(500, 'x')).size() <= 200);
}

TEST_CASE("mcp mode: the limit of a client's subscription is told apart from other failures (ADR 0083)") {
  // Antigravity on the platformer (Test_game, T-0006): the quota of the plan ran out in the middle of a run.
  CHECK(models::quota_reached(
            R"(AGY_ERROR: {"short_error":"RESOURCE_EXHAUSTED (code 429): Individual quota reached. Please upgrade your subscription to increase your limits. Resets in 2h1m39s.","status":"RESOURCE_EXHAUSTED","erro...)") ==
        "RESOURCE_EXHAUSTED (code 429): Individual quota reached. Please upgrade your subscription to increase your limits. Resets in 2h1m39s.");
  CHECK(models::quota_reached("Error: 429 Too Many Requests") == "Error: 429 Too Many Requests");
  CHECK_FALSE(models::quota_reached("Error: Rate limit exceeded, retry later").empty());
  CHECK(models::quota_reached("Error: Model seaglass-alpha-free has been deprecated.").empty());
  CHECK(models::quota_reached("").empty());
}

TEST_CASE("mcp mode: when a quota comes back, as its client says it (ADR 0085)") {
  CHECK(models::quota_reset_s("Individual quota reached. Resets in 2h1m39s.") == 2 * 3600 + 60 + 39);
  CHECK(models::quota_reset_s("limit reached, resets in 45m") == 45 * 60);
  CHECK(models::quota_reset_s("Rate limit exceeded. Please try again in 20s") == 20);
  CHECK(models::quota_reset_s("Please retry after 3 minutes") == 180);
  CHECK(models::quota_reset_s("retry in 1 day 2 hours") == 26 * 3600);
  CHECK(models::quota_reset_s("Please retry in 28.5s.") == 29);
  CHECK(models::quota_reset_s("429 Too Many Requests") == 0);  // not said
  CHECK(models::quota_reset_s("resets 11:50pm (Asia/Bishkek)") == 0);
  CHECK(models::quota_reset_s("") == 0);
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
  auto in = [&](const char* text) { return models::clock_reset_s(text, now); };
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
  CHECK(models::RunLauncher::limit_pause_s("resets 7:20pm", now) == 5 * 60 + models::RunLauncher::quota_margin_s);
  CHECK(models::RunLauncher::limit_pause_s("resets 8:20pm", now) == models::RunLauncher::limit_check_s);
  CHECK(models::RunLauncher::limit_pause_s("You've hit your limit", now) == models::RunLauncher::limit_retry_s);
}

TEST_CASE("mcp mode: an error of several lines is told by its first one (ADR 0086)") {
  CHECK(models::answer_of(
            R"({"type":"result","is_error":true,"result":"API Error: the safeguards flagged this message.\n\nStart a new session.\n\nMessage ID: msg_01"})") ==
        "API Error: the safeguards flagged this message.");
  CHECK(models::answer_of(R"({"type":"result","is_error":false,"result":"I looked.\nThe tools are not available."})") ==
        "The tools are not available.");
  CHECK(models::answer_of("plain").empty());
}

TEST_CASE("mcp mode: a pause holds the client it is about, not another one (ADR 0085)") {
  test::TempDir d;
  models::McpQueue q(d.path());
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

#ifndef _WIN32  // setenv
TEST_CASE("mcp mode: a session's PWD is the folder it starts in, not the one of the program that starts it (ADR 0076)") {
  // `opencode run` changes to $PWD before it reads its config: with the PWD of karkas-gui (a folder inside another
  // project) it served that project's karkas and the run's turn waited forever.
  ::setenv("PWD", "/somewhere/else", 1);
  ::setenv("OLDPWD", "/before", 1);
  auto env = models::RunLauncher::session_environment("/tmp/karkas-launch/proj-1");
  CHECK(std::count(env.begin(), env.end(), std::string("PWD=/tmp/karkas-launch/proj-1")) == 1);
  CHECK(std::none_of(env.begin(), env.end(), [](const std::string& v) { return v == "PWD=/somewhere/else" || v.starts_with("OLDPWD="); }));
  CHECK(std::count_if(env.begin(), env.end(), [](const std::string& v) { return v.starts_with("PWD="); }) == 1);
}
#endif

TEST_CASE("mcp mode: a client that cannot be started stops the run with the reason (ADR 0084)") {
  test::TempDir d{"launch_none"};
  const models::McpQueue q(d.path() / ".karkas" / "mcp");
  REQUIRE(q.put(waiting_turn(1), "{}"));
  project::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "kk-no-such-client {run}";
  models::RunLauncher l(d.path(), cfg);
  l.start();
  for (int i = 0; i < 150 && !q.failure("R-001"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  l.stop();
  const auto why = q.failure("R-001").value_or("");
  CHECK_MESSAGE(base::contains(why, "was started twice"), why);
  CHECK_MESSAGE(base::contains(why, "kk-no-such-client"), why);
}

TEST_CASE("mcp mode: a session that answered turns before it ended is followed by another, however often (ADR 0084)") {
  test::TempDir d{"launch_more"};
  const models::McpQueue q(d.path() / ".karkas" / "mcp");
  // It answers one turn (the first time R-001, then R-002, ...) and ends, as a client on a small context does.
  const auto fake = stand_in(d / "fake-one",
                             "n=$(cat \"$KK_FAKE_OUT/n\" 2>/dev/null || echo 1)\necho $((n+1)) > \"$KK_FAKE_OUT/n\"\n"
                             "echo '{}' > \"$KK_FAKE_OUT/.karkas/mcp/turns/R-00$n.resp.json\"\n",
                             "set n=1\nif exist \"%KK_FAKE_OUT%\\n\" set /p n=<\"%KK_FAKE_OUT%\\n\"\nset /a next=n+1\n"
                             ">\"%KK_FAKE_OUT%\\n\" echo %next%\n"
                             ">\"%KK_FAKE_OUT%\\.karkas\\mcp\\turns\\R-00%n%.resp.json\" echo {}\nexit /b 0\n");
  base::set_env("KK_FAKE_OUT", d.path().string());
  project::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
  models::RunLauncher l(d.path(), cfg);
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
  CHECK(models::connection_failed(lost) == "API Error: Can't reach the API server — check your internet or DNS (EAI_AGAIN)");
  CHECK(models::connection_failed(R"({"type":"result","is_error":true,"result":"API Error: getaddrinfo ENOTFOUND api.anthropic.com"})") ==
        "API Error: getaddrinfo ENOTFOUND api.anthropic.com");
  // What an agent says of the project's own network code is no lost connection.
  CHECK(models::connection_failed(R"({"type":"result","is_error":false,"result":"the test saw ECONNREFUSED"})").empty());
  CHECK(models::connection_failed(R"({"type":"result","is_error":true,"api_error":"usage_limit_reached","result":"You've hit your limit"})").empty());
  CHECK(models::connection_failed("not json").empty());

  // The lost connection comes on stdout with exit 1 and nothing on stderr: the tries are spread and do not count.
  test::TempDir d{"launch_net_claude"};
  const models::McpQueue q(d.path() / ".karkas" / "mcp");
  REQUIRE(q.put(waiting_turn(1), "{}"));
  test::write(d / "lost.json", lost + "\n");
  const auto fake = stand_in(d / "fake-net", "echo x >> \"$KK_FAKE_OUT/starts\"\ncat \"$KK_FAKE_OUT/lost.json\"\nexit 1\n",
                             "echo x>>\"%KK_FAKE_OUT%\\starts\"\ntype \"%KK_FAKE_OUT%\\lost.json\"\nexit /b 1\n");
  base::set_env("KK_FAKE_OUT", d.path().string());
  project::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
  const int wait = std::exchange(models::RunLauncher::network_wait_s, 1);
  const int tries = std::exchange(models::RunLauncher::network_tries, 2);
  {
    models::RunLauncher l(d.path(), cfg);
    l.start();
    for (int i = 0; i < 300 && !q.failure("R-001"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    l.stop();
  }
  models::RunLauncher::network_wait_s = wait;
  models::RunLauncher::network_tries = tries;
  const auto why = q.failure("R-001").value_or("");
  CHECK_MESSAGE(base::contains(why, "has no connection to its server: \"API Error: Can't reach the API server"), why);
}

TEST_CASE("mcp mode: a client without a connection is tried again after a while, then the run says so (ADR 0084)") {
  // Antigravity when the network went away: the first session says it, the next one fails with other words at once.
  const std::string first = "error: There was a network issue connecting to the server, please try again.";
  const std::string refused = R"(AGY_ERROR: {"short_error":"Post \"https://x/v1\": dial tcp: lookup x: no such host","retryable":true})";
  CHECK(models::network_lost(first + "\n" + refused) == first);
  CHECK(models::network_lost(refused) == "Post \"https://x/v1\": dial tcp: lookup x: no such host");
  CHECK(models::network_lost("Error: Model x is deprecated.").empty());

  test::TempDir d{"launch_net"};
  const models::McpQueue q(d.path() / ".karkas" / "mcp");
  REQUIRE(q.put(waiting_turn(1), "{}"));
  const auto fake = stand_in(d / "fake-net",
                             "echo x >> \"$KK_FAKE_OUT/starts\"\nif [ -e \"$KK_FAKE_OUT/cut\" ]; then echo 'error: no valid model' >&2; exit 3; fi\n"
                             "touch \"$KK_FAKE_OUT/cut\"\necho 'error: There was a network issue' >&2\nexit 3\n",
                             "echo x>>\"%KK_FAKE_OUT%\\starts\"\nif exist \"%KK_FAKE_OUT%\\cut\" (echo error: no valid model>&2& exit /b 3)\n"
                             "echo cut>\"%KK_FAKE_OUT%\\cut\"\necho error: There was a network issue>&2\nexit /b 3\n");
  base::set_env("KK_FAKE_OUT", d.path().string());
  project::Config cfg;
  cfg.mcp_launch = "custom";
  cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
  const int wait = std::exchange(models::RunLauncher::network_wait_s, 1);
  const int tries = std::exchange(models::RunLauncher::network_tries, 2);
  {
    models::RunLauncher l(d.path(), cfg);
    l.start();
    for (int i = 0; i < 300 && !q.failure("R-001"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    l.stop();
  }
  models::RunLauncher::network_wait_s = wait;
  models::RunLauncher::network_tries = tries;
  const auto why = q.failure("R-001").value_or("");
  CHECK_MESSAGE(base::contains(why, "has no connection to its server: \"error: There was a network issue\" (4 tries)"), why);
  const auto starts = test::read(d / "starts");
  CHECK(std::count(starts.begin(), starts.end(), 'x') == 4);  // two that did not count, then the two of every run
}

TEST_CASE("mcp mode: a client found outside PATH has its own folder first on PATH (ADR 0084)") {
  test::TempDir d{"launch_path"};
  const auto env = models::RunLauncher::session_environment({}, d.path());
  int paths = 0;
  for (const auto& kv : env) {
    if (!base::to_lower(kv).starts_with("path=")) continue;
    ++paths;
    CHECK_MESSAGE(kv.substr(5).starts_with(d.path().string() + base::path_list_separator()), kv);
  }
  CHECK(paths == 1);
}

TEST_CASE("mcp mode: a picture of a tool result is a line that names its file (ADR 0093)") {
  test::TempDir d;
  models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn t;
  t.id = "D-002";
  t.run = "D.jsonl";
  t.ticket = "T-0001";
  t.role = "designer";
  t.block = "root";
  t.tier = "medium";
  t.seq = 2;
  t.ts = base::unix_now();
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
  auto text = models::McpTurns(d.path()).next("D.jsonl", 1, false);
  CHECK_MESSAGE(base::contains(text, "screenshot 1 (390x844)\n[image] " + shot), text);
}

TEST_CASE("mcp mode: a client that answers for the assistant is told how the human gets an answer (ADR 0098)") {
  json req = {{"id", "R-001"},
              {"system", "You talk with the human."},
              {"tools", {{{"name", "look"}, {"description", "a look"}, {"input_schema", {{"type", "object"}}}}}},
              {"messages", {{{"role", "user"}, {"content", {{{"type", "text"}, {"text", "hello"}}}}}}},
              {"converses", true}};
  auto t = waiting_turn(1);
  t.role = "assistant";
  for (const bool whole : {true, false}) {
    CAPTURE(whole);
    const auto text = models::format_turn(t, req.dump(), whole);
    CHECK_MESSAGE(base::contains(text, "calls=[]"), text);
    CHECK_FALSE(base::contains(text, "optional thoughts"));
    CHECK_FALSE(base::contains(text, "The run ends with the tool"));
  }
  // The same after a run the client served already, whose rules and tools are not repeated.
  const json seen = {{"run", "Q.jsonl"}, {"role", "assistant"}, {"block", ""},
                     {"system", fmt::format("{:016x}", base::fnv1a64("You talk with the human."))},
                     {"tools", fmt::format("{:016x}", base::fnv1a64("look()\na look\n"))}, {"sections", json::object()}};
  const auto again = models::format_turn(t, req.dump(), true, seen.dump());
  CHECK_MESSAGE(base::contains(again, "as in run Q.jsonl"), again);
  CHECK(base::contains(again, "calls=[]"));
  // Any other agent ends with its tool.
  req.erase("converses");
  const auto worker = models::format_turn(waiting_turn(1), req.dump(), true);
  CHECK_FALSE(base::contains(worker, "calls=[]"));
  CHECK(base::contains(worker, "The run ends with the tool"));
}

TEST_CASE("mcp mode: the client that answers for the assistant gets the runs of the agents it started (ADR 0098)") {
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / "A.jsonl",
                           R"({"type":"run_start","ticket":"","role":"assistant","block":"root"})" "\n"));
  const models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn started;
  started.id = "B-001";
  started.run = "B.jsonl";
  started.ticket = "T-0001";
  started.role = "orchestrator";
  started.tier = "strong";
  started.seq = 1;
  started.ts = base::unix_now();
  REQUIRE(q.put(started, R"({"id":"B-001","system":"route it","tools":[],"messages":[]})"));
  models::McpTurns turns(d.path());
  const auto got = turns.next("A.jsonl", 1, false);
  CHECK_MESSAGE(base::contains(got, "Your run A.jsonl waits for this one"), got);
  CHECK(base::contains(got, "route it"));
  // A run of no ticket that is not the assistant's waits for nobody.
  std::filesystem::remove(d.path() / ".karkas" / "mcp" / "turns" / "B-001.taken");
  REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / "A.jsonl", R"({"type":"run_start","ticket":"","role":"architect","block":"root"})" "\n"));
  CHECK(base::contains(turns.next("A.jsonl", 1, false), "No turn of run A.jsonl waits yet"));
}

TEST_CASE("mcp mode: the client that answers for the assistant goes back to its run when the work it started has ended (ADR 0098)") {
  test::TempDir d;
  const auto runs = d.path() / ".karkas" / "runs";
  std::filesystem::create_directories(runs);
  const std::string began = R"({"type":"run_start","ticket":"","role":"assistant","block":"root"})" "\n";
  REQUIRE(base::write_file(runs / "A.jsonl", began));
  project::TicketStore store(d.path());
  REQUIRE(store.create(project::TicketKind::Feature, "human", "a limiter", {}, ""));
  const models::McpQueue q(d.path() / ".karkas" / "mcp");
  models::McpTurn started;
  started.id = "B-001";
  started.run = "B.jsonl";
  started.ticket = "T-0001";
  started.role = "orchestrator";
  started.tier = "strong";
  started.seq = 1;
  started.ts = base::unix_now();
  REQUIRE(q.put(started, R"({"id":"B-001","system":"route it","tools":[],"messages":[]})"));
  models::McpTurns turns(d.path());
  REQUIRE(base::contains(turns.next("A.jsonl", 1, false, "A-001"), "route it"));
  REQUIRE(base::write_file(runs / "B.jsonl", R"({"type":"run_start","ticket":"T-0001","role":"orchestrator","block":"root"})" "\n"
                                             R"({"type":"run_end","outcome":"terminal"})" "\n"));
  q.remove("B-001");
  // The tests run, or the ticket has ended: either way its own run is the next to ask for.
  for (const bool closed : {false, true}) {
    CAPTURE(closed);
    if (closed) REQUIRE(store.set_status("T-0001", project::TicketStatus::Closed));
    const auto then = turns.next("B.jsonl", 0, false);
    CHECK_MESSAGE(base::contains(then, "Run B.jsonl ended"), then);
    CHECK_MESSAGE(base::contains(then, "kk_agent_next(run=\"A.jsonl\", after=\"A-001\")"), then);
    CHECK_FALSE(base::contains(then, "Stop"));
    CHECK_FALSE(base::contains(then, "nothing is left"));
  }
  // Its answer given, nothing follows.
  REQUIRE(base::write_file(runs / "A.jsonl", began + R"({"type":"run_end","outcome":"answer"})" "\n"));
  const auto done = turns.next("A.jsonl", 1, false);
  CHECK_MESSAGE(base::contains(done, "Run A.jsonl ended: answer. Nothing is left to serve"), done);
  CHECK(base::contains(turns.next("B.jsonl", 0, false), "nothing is left to serve"));
}

TEST_CASE("mcp mode: a session Karkas started is told to stop when the program it serves was killed (ADR 0098)") {
  // The assistant's session waits while the agents work. The window closed meanwhile, the program ended without a word in its journal:
  // the session went on asking for the next turn, for ever and on the user's account.
  test::TempDir d;
  const auto run = d.path() / ".karkas" / "runs" / "A.jsonl";
  std::filesystem::create_directories(run.parent_path());
  const auto began = [&](int pid) {
    REQUIRE(base::write_file(run, fmt::format(R"({{"type":"run_start","ticket":"","role":"assistant","block":"root","pid":{}}})" "\n", pid)));
  };
  const auto marker = models::RunLauncher::marker(d.path(), "A.jsonl");
  std::filesystem::create_directories(marker.parent_path());
  REQUIRE(base::write_file(marker, "\n"));
  models::McpTurns turns(d.path());
  began(base::current_pid());
  CHECK(base::contains(turns.next("A.jsonl", 0, false), "No turn of run A.jsonl waits yet"));
  began(999999999);
  const auto ended = turns.next("A.jsonl", 0, false);
  CHECK_MESSAGE(base::contains(ended, "Run A.jsonl ended: its program was stopped. Nothing is left to serve. Stop."), ended);
  // Who serves by hand may sit in a sandbox that does not see the program, and a person sees that nothing comes.
  std::filesystem::remove(marker);
  CHECK(base::contains(turns.next("A.jsonl", 0, false), "No turn of run A.jsonl waits yet"));
}

TEST_CASE("mcp mode: a session for the assistant starts at once, nobody else would take its turn (ADR 0098)") {
  const auto took = [](const char* role) {
    test::TempDir d{"launch_talk"};
    const models::McpQueue q(d.path() / ".karkas" / "mcp");
    const auto fake = stand_in(d / "fake-talk", "echo '{}' > \"$KK_FAKE_OUT/.karkas/mcp/turns/R-001.resp.json\"\n",
                               ">\"%KK_FAKE_OUT%\\.karkas\\mcp\\turns\\R-001.resp.json\" echo {}\nexit /b 0\n");
    base::set_env("KK_FAKE_OUT", d.path().string());
    project::Config cfg;
    cfg.mcp_launch = "custom";
    cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
    models::RunLauncher l(d.path(), cfg);
    auto t = waiting_turn(1);
    t.role = role;
    t.ts = base::unix_now();
    REQUIRE(q.put(t, "{}"));
    const auto from = std::chrono::steady_clock::now();
    l.start();
    for (int i = 0; i < 150 && !q.response(t.id); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto after = std::chrono::steady_clock::now() - from;
    CHECK(q.response(t.id));
    l.stop();
    return after;
  };
  CHECK(took("assistant") < std::chrono::milliseconds(1900));
  CHECK(took("worker") > std::chrono::milliseconds(1900));  // the session of a parent run may take it first
}

TEST_CASE("mcp mode: a ticket waits for the sessions of its agents, not for the assistant's, which waits for it (bugs.txt 31)") {
  // The assistant has a ticket run and hears of its result as the answer to its call. The end of the ticket waited 30 s for that session.
  const auto settles = [](const char* role) {
    test::TempDir d{"launch_settle"};
    const models::McpQueue q(d.path() / ".karkas" / "mcp");
    test::write(d / "hold", "");
    const auto fake = stand_in(d / "fake-hold", "while [ -e \"$KK_FAKE_OUT/hold\" ]; do sleep 0.05; done\n",
                               ":wait\nif exist \"%KK_FAKE_OUT%\\hold\" (\nping -n 1 127.0.0.1 >nul\ngoto wait\n)\nexit /b 0\n");
    base::set_env("KK_FAKE_OUT", d.path().string());
    project::Config cfg;
    cfg.mcp_launch = "custom";
    cfg.mcp_launch_template = "\"" + fake.string() + "\" {run}";
    models::RunLauncher l(d.path(), cfg);
    auto t = waiting_turn(1);
    t.role = role;
    REQUIRE(q.put(t, "{}"));
    l.start();
    for (int i = 0; i < 200 && l.launched().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    REQUIRE(l.launched().size() == 1);
    const bool alone = l.settle(1);
    std::filesystem::remove(d / "hold");
    CHECK(l.settle(20));  // its session has ended
    l.stop();
    return alone;
  };
  CHECK(settles("assistant"));
  CHECK_FALSE(settles("worker"));
}

TEST_CASE("mcp mode: a session Karkas started is let go when its run has ended, whatever the ticket does next (bugs.txt 31)") {
  // Its cost is read when it has ended: held for the ticket's next run, which gets a session of its own, it held the ticket up.
  test::TempDir d;
  std::filesystem::create_directories(d.path() / ".karkas" / "runs");
  project::TicketStore store(d.path());
  REQUIRE(store.create(project::TicketKind::Feature, "human", "a limiter", {}, ""));
  REQUIRE(base::write_file(d.path() / ".karkas" / "runs" / "W.jsonl", R"({"type":"run_start","ticket":"T-0001","role":"worker","block":"b"})" "\n"
                                                                     R"({"type":"run_end","outcome":"terminal"})" "\n"));
  models::McpTurns turns(d.path());
  const auto waited = [&] {
    const auto from = std::chrono::steady_clock::now();
    const auto text = turns.next("W.jsonl", 2, false);
    CHECK_MESSAGE(base::contains(text, "Run W.jsonl ended"), text);
    CHECK_MESSAGE(base::contains(text, "Stop"), text);
    return std::chrono::steady_clock::now() - from;
  };
  CHECK(waited() >= std::chrono::milliseconds(1900));  // who serves by hand goes on with the next one
  const auto marker = models::RunLauncher::marker(d.path(), "W.jsonl");
  std::filesystem::create_directories(marker.parent_path());
  REQUIRE(base::write_file(marker, "\n"));
  CHECK(waited() < std::chrono::milliseconds(1000));
}
