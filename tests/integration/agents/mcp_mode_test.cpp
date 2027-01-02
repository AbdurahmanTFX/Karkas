// Agents in mode "mcp" (docs/adr/0024): the same engine and protocol as with an API; an MCP
// client — here a thread playing Claude Code — is the model and answers every turn through the
// queue (kk_agent_next / kk_agent_act).
#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "kk/agents/engine.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/launcher.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/models/mcp_turns.hpp"
#include "kk/models/session_report.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"
#include "kk/test/indexed.hpp"
#include "kk/test/stand_in.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using namespace kk::test;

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
    models::McpTurns turns(p.path());
    while (!done) {
      auto text = turns.next("", 1, false);
      auto id = turn_id(text);
      if (id.empty()) continue;
      auto call = [&](const json& calls) {
        auto r = turns.act(id, "", calls.dump(), 20);
        return r ? *r : r.error().message;
      };
      if (base::contains(text, "orchestrator at the project")) {
        seen.emplace_back("orchestrator");
        CHECK(base::contains(text, "=== SYSTEM ==="));
        CHECK(base::contains(text, "dispatch("));
        CHECK(base::contains(text, "Claude Code subagent karkas-strong"));
        auto r = call(json::array({{{"name", "dispatch"},
                                    {"input", {{"block", "stream"}, {"suspect", {"stream", "dsp"}}, {"difficulty", "M"},
                                               {"why", "frames dropped before dsp; ring runs empty"}}}}}));
        CHECK(base::contains(r, "ended"));
      } else if (base::contains(text, "navigator at stream")) {
        seen.emplace_back("navigator");
        call(json::array({{{"name", "dispatch"},
                           {"input", {{"block", "stream.ring"}, {"suspect", {"stream.ring", "stream.pump"}},
                                      {"ruled_out", {"stream.pump"}}, {"difficulty", "M"}, {"why", "drops at wraparound"}}}}}));
      } else if (base::contains(text, "worker at stream.ring")) {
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
        CHECK(base::contains(*later, "after=\"" + id + "\""));
        auto run = id.substr(0, id.rfind('-')) + ".jsonl";
        auto fresh = turns.next(run, 20, false);  // a client new to the run (a subagent) gets all of it
        CHECK(base::contains(fresh, "=== SYSTEM ==="));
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
  CHECK(base::contains(t, "status  closed"));
  CHECK(base::contains(t, "L0 orchestrator at=root suspect=stream,dsp pick=stream difficulty=M"));
  CHECK(base::contains(t, "L1 navigator    at=stream suspect=stream.ring,stream.pump ruled_out=stream.pump pick=stream.ring"));
  CHECK(base::contains(t, "outcome=fixed"));
  CHECK(base::contains(test::read(p / "blocks/stream/ring/block.ksl"), "hist    T-0001 off-by-one at wraparound -> mask index"));
  REQUIRE(seen.size() == 3);
  CHECK(seen[0] == "orchestrator");
  CHECK(seen[1] == "navigator");
  CHECK(seen[2] == "worker");
  // The read ran in the worker's sandbox and only its result came back (only what is new).
  CHECK(base::contains(worker_after_read, "=== NEW SINCE YOUR LAST ANSWER ==="));
  CHECK(base::contains(worker_after_read, "--- result of read_file ---"));
  CHECK(base::contains(worker_after_read, "std::atomic"));
  CHECK_FALSE(base::contains(worker_after_read, "=== SYSTEM ==="));
  CHECK(base::contains(worker_delta, "=== NEW SINCE YOUR LAST ANSWER ==="));
  CHECK(base::contains(worker_delta, "--- result of list_dir ---"));
  CHECK(base::contains(worker_delta, "ring.cpp"));
  CHECK_FALSE(base::contains(worker_delta, "=== SYSTEM ==="));
  // The journals say who answered: provider mcp, with an estimate of the client's tokens and cost
  // from the turns (ADR 0026), not a bill.
  auto runs = test::open_index(p.path())->runs();
  REQUIRE(runs.size() == 3);
  for (const auto& run : runs) {
    CHECK(run.provider == "mcp");
    CHECK(run.input_tokens > 0);
    CHECK(run.cost_usd > 0.0);
  }
  // Nothing is left in the queue.
  CHECK(models::McpQueue(p / ".karkas" / "mcp").waiting().empty());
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
  CHECK(base::contains(t, "no MCP client answered"));
  CHECK(models::McpQueue(p / ".karkas" / "mcp").waiting().empty());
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
    models::McpTurns turns(p.path());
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
    CHECK(base::contains(*a, "ended"));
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
  CHECK(base::contains(nested_text, "waits for this one"));
  CHECK(base::contains(nested_text, "ask at stream"));
  CHECK(base::contains(orchestrator_again, "yes, at the wraparound of the index"));
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK(base::contains(t, "asked; a human decides"));
  CHECK(models::McpQueue(p / ".karkas" / "mcp").waiting().empty());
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
    models::McpTurns turns(p.path());
    std::vector<std::string> served;
    int orchestrators = 0;
    while (!done) {
      auto text = turns.next("", 1, false, "", served);
      auto id = turn_id(text);
      if (id.empty()) continue;
      served.push_back(id.substr(0, id.rfind('-')) + ".jsonl");
      auto act = [&](const json& calls) { (void)turns.act(id, "", calls.dump(), 20); };
      if (base::contains(text, "orchestrator at the project")) {
        if (++orchestrators == 1) {
          act(json::array({{{"name", "dispatch"}, {"input", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "ring part"}}}}}));
        } else {
          second_orchestrator = text;
          act(json::array({{{"name", "close"}, {"input", {{"verdict", "done"}, {"note", "in place"}}}}}));
        }
      } else if (base::contains(text, "worker at stream.ring")) {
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
  CHECK_FALSE(base::contains(second_orchestrator, "=== SYSTEM ==="));
  CHECK_FALSE(base::contains(second_orchestrator, "=== TOOLS"));
  CHECK(base::contains(second_orchestrator, "the same system prompt and tools (not repeated)"));
  CHECK(base::contains(second_orchestrator, "(unchanged since run "));
  CHECK(base::contains(second_orchestrator, "pick=stream.ring"));
  // The journals hold an estimate of the client's tokens from what went to it and back.
  auto runs = test::open_index(p.path())->runs();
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
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by the stand-in session"));
  auto args = test::read(p / "args");
  CHECK(base::contains(args, "--model\nm-strong\n"));  // the model of the orchestrator's tier
  CHECK(base::contains(args, "--tools\n\n--allowedTools\nmcp__karkas__kk_agent_next\nmcp__karkas__kk_agent_act\n"));
  CHECK(base::contains(args, "--strict-mcp-config"));
  auto env = test::read(p / "env");
  CHECK_FALSE(base::contains(env, "ANTHROPIC_API_KEY"));
  CHECK(base::contains(env, "MCP_TOOL_TIMEOUT=900000"));
  // The run is marked as served by Karkas: a client's kk_agent_next leaves it alone.
  bool marked = false;
  for (const auto& f : std::filesystem::directory_iterator(p / ".karkas/mcp/launch")) marked = marked || f.path().extension() == ".served";
  CHECK(marked);
  auto mcp_json = test::read(p / ".karkas/mcp/launch/mcp.json");
  CHECK(base::contains(mcp_json, "--only-agent"));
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
  const models::McpQueue queue(p.path() / ".karkas" / "mcp");
  test::write(p / ".karkas/mcp/client_allowed", std::to_string(base::unix_now() - 60));  // a yes to an earlier command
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
  auto where = std::make_shared<models::DiscoverOptions>();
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
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served after the yes"));
}
#endif

#ifndef _WIN32  // the stand-in for claude is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: a session that hits the claude.ai usage limit pauses the launches, the turn waits and the try does not count (ADR 0029)") {
  CHECK(models::usage_limit(
            R"J({"type":"result","subtype":"success","is_error":true,"api_error_status":429,"api_error":"usage_limit_reached","result":"You've hit your 5-hour limit · resets 11:50pm (Asia/Bishkek)"})J") ==
        "You've hit your 5-hour limit · resets 11:50pm (Asia/Bishkek)");
  CHECK(models::usage_limit(R"({"type":"result","is_error":false,"result":"done"})").empty());
  CHECK(models::usage_limit(R"({"type":"result","is_error":true,"api_error_status":"429","result":"overloaded"})").empty());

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
  const int old_retry = models::RunLauncher::limit_retry_s;
  models::RunLauncher::limit_retry_s = 8;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  auto waited = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count();
  models::RunLauncher::limit_retry_s = old_retry;
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(ticket, "served after the pause"), ticket);
  CHECK(test::read(p / "starts") == "2\n");  // one failed start, one after the pause: not a third
  CHECK(waited >= 8);                         // it waited for the pause, past mcp_wait_s
  CHECK(models::McpQueue(p / ".karkas/mcp").paused_until() == 0);
  // The failed start costs nothing and is no row of costs.jsonl.
  CHECK_FALSE(base::contains(base::read_file(p / ".karkas/mcp/launch/costs.jsonl").value_or(""), "\"is_error\":true"));
}
#endif

#ifndef _WIN32  // the stand-in for claude is a shell script (docs/adr/0046)
TEST_CASE("mcp mode: a run whose model's safeguards refuse it goes on at once with the next tier's model (ADR 0029)") {
  CHECK_FALSE(models::refusal(
                  R"J({"type":"result","is_error":true,"stop_reason":"refusal","result":"API Error: Sonnet 5.5's safeguards flagged this message (https://www.anthropic.com/legal/aup)."})J")
                  .empty());
  CHECK(models::refusal(R"({"type":"result","is_error":false,"stop_reason":"end_turn","result":"done"})").empty());

  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.agents_mode = "mcp";
  cfg.mcp_wait_s = 60;
  cfg.mcp_launch = "claude";
  cfg.roles["orchestrator"] = "medium";  // the first run on m-medium, which refuses
  cfg.mcp_maps.roles["orchestrator"] = "medium";
  {
    models::RunLauncher l(p.path(), cfg);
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
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by the stronger model"));
  CHECK(test::read(p / "models") == "m-medium\nm-strong\n");
  // The refused try's cost is a row of costs.jsonl (a refusal is billed).
  CHECK(base::contains(base::read_file(p / ".karkas/mcp/launch/costs.jsonl").value_or(""), "\"model\":\"m-medium\""));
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
  project::Price price{1.5, 7.5, 0.075};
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
printf '%s\n' '{"conversation_id":"c1","status":"SUCCESS","response":"Run ended.\n","duration_seconds":7.75,"num_turns":1,"usage":{"input_tokens":16746,"output_tokens":470,"thinking_tokens":202,"cache_read_tokens":24164,"total_tokens":17216}}'
)SH");
  std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
  cfg.mcp_launch_command = fake.string();
  base::set_env("KK_FAKE_OUT", p.path().string());
  const std::string old_home = base::home_dir().string();
  base::set_env("HOME", home.path().string());
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto r = (*e)->task("the ring can be reset");
  base::set_env("HOME", old_home);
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
  CHECK_MESSAGE(base::contains(ticket, fmt::format("in=16746 out=470 cache_write=0 cache_read=24164 usd={:.4f}", row["cost_usd"].get<double>())), ticket);
}
#endif

TEST_CASE("mcp mode: any MCP client works with zero [models.*] configured (ADR 0055)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  project::Config cfg;  // intentionally empty cfg.models!
  cfg.agents_mode = "mcp";
  cfg.mcp_client = "any";
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  std::string seen_turn;
  std::thread client([&] {
    models::McpTurns turns(p.path());
    seen_turn = turns.next("", 20, false);
    auto sp = seen_turn.find(' ');
    auto sp2 = seen_turn.find(' ', sp + 1);
    std::string id = seen_turn.substr(sp + 1, sp2 - sp - 1);
    (void)turns.act(id, "done", R"([{"name":"escalate","input":{"note":"answered by generic MCP client"}}])", 10);
  });
  auto r = (*e)->task("add a gain knob");
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(seen_turn, "(any MCP client)"));
  CHECK_FALSE(base::contains(seen_turn, "Claude Code subagent"));
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "answered by generic MCP client"));
}

TEST_CASE("mcp mode: with Claude Code as the client every role has a model without [models.*] (ADR 0086)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  project::Config cfg;
  cfg.agents_mode = "mcp";
  cfg.mcp_client = "claude";
  cfg.models["mcp_claude"] = {"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};  // what `karkas ai connect claude` writes
  cfg.mcp_wait_s = 30;
  cfg.mcp_launch = "off";
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  models::McpTurn seen;
  std::thread client([&] {
    models::McpTurns turns(p.path());
    turns.set_client("claude");
    auto text = turns.next("", 20, false);
    if (auto w = models::McpQueue(p.path() / ".karkas" / "mcp").waiting(); !w.empty()) seen = w.front();
    (void)turns.act(turn_id(text), "done", R"([{"name":"escalate","input":{"note":"answered by Claude Code"}}])", 10);
  });
  auto r = (*e)->task("add a gain knob");
  client.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "answered by Claude Code"), test::read(p / ".karkas/tickets/T-0001.ksl"));
  CHECK(seen.tier == "strong");
  CHECK(seen.client == "claude");
  CHECK(seen.model == "claude-sonnet-5-5");
}

TEST_CASE("mcp mode: a level pinned to a provider=mcp tier runs through MCP even when [agents] mode is api (ADR 0055)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  project::Config cfg;
  cfg.agents_mode = "api";
  cfg.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  cfg.api_maps.levels[0] = "mcp_agy";
  project::activate_mode(cfg);
  cfg.mcp_wait_s = 30;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  std::string seen_turn;
  std::thread client([&] {
    models::McpTurns turns(p.path());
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
  CHECK(base::contains(seen_turn, "model: tier mcp_agy (MCP client Antigravity)"));
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "level 0 served via per-tier MCP"));
}

TEST_CASE("mcp mode: the turns of a tier bound to a client go only to that client's server (ADR 0056)") {
  test::FixtureCopy p{"wavkit"};
  test::FakeTests tests;
  project::Config cfg;
  cfg.agents_mode = "api";
  cfg.models["mcp_agy"] = {"mcp", "", "", "", "auto", "", "agy"};
  cfg.api_maps.levels[0] = "mcp_agy";
  project::activate_mode(cfg);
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
    models::McpTurns cursor(p.path());
    cursor.set_client("cursor");
    models::McpTurns agy(p.path());
    agy.set_client("agy");
    // Wait until the orchestrator's turn is in the queue.
    cursor_list = cursor.next("", 20, true);
    cursor_next = cursor.next("", 0, false);
    auto run = models::McpQueue(p.path() / ".karkas" / "mcp").waiting().front().run;
    cursor_by_run = cursor.next(run, 0, false);
    agy_turn = agy.next("", 5, false);
    auto id = turn_id(agy_turn);
    (void)agy.act(id, "done", R"([{"name":"escalate","input":{"note":"served by Antigravity"}}])", 10);
  });
  auto r = (*e)->task("add a limiter");
  clients.join();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(cursor_list, "for Antigravity"));
  CHECK(base::contains(cursor_list, "not yours, leave it to that client"));
  CHECK(base::contains(cursor_next, "No agent turn for you waits; others wait for Antigravity"));
  CHECK(base::contains(cursor_by_run, "is for Antigravity (tier mcp_agy): leave it to that client"));
  CHECK(agy_turn.starts_with("TURN "));
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by Antigravity"));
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
  model.then([](const models::Request&) {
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
  CHECK_MESSAGE(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "after the quota"), test::read(p / ".karkas/tickets/T-0001.ksl"));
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
  const int old_margin = models::RunLauncher::quota_margin_s;
  models::RunLauncher::quota_margin_s = 1;
  agents::EngineOptions o;
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  auto t0 = std::chrono::steady_clock::now();
  auto r = (*e)->task("the ring can be reset");
  models::RunLauncher::quota_margin_s = old_margin;
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(8));
  const auto ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(ticket, "served after the quota came back"), ticket);
  CHECK(test::read(p / "starts") == "2\n");
  CHECK(models::McpQueue(p / ".karkas/mcp").paused_until() == 0);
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
  CHECK_MESSAGE(base::contains(ticket, "Individual quota reached"), ticket);
  CHECK_MESSAGE(base::contains(ticket, "Who works where"), ticket);
  CHECK(models::McpQueue(p / ".karkas/mcp").waiting().empty());  // nothing left for another client to take
  // Continue before the limit resets starts no session: it says when the quota is back (ADR 0085).
  t0 = std::chrono::steady_clock::now();
  r = (*e)->run_ticket("T-0001", true);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(30));
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(test::read(p / "starts") == "1\n");
  ticket = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(ticket, "has no quota until"), ticket);
  CHECK_MESSAGE(base::contains(ticket, ".karkas/mcp/paused/claude"), ticket);  // the way out when it is back earlier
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
  CHECK(base::contains(test::read(p / ".karkas/tickets/T-0001.ksl"), "served by the stand-in gemini"));
  const std::string cwd(base::trim(test::read(p / "cwd")));
  CHECK_FALSE(cwd.empty());
  CHECK_FALSE(cwd.starts_with(std::filesystem::weakly_canonical(p.path()).string()));
  // PWD names that folder too: OpenCode takes its project from PWD, not from the folder it was started in.
  if (std::filesystem::exists(p / "pwd_env")) CHECK(base::trim(test::read(p / "pwd_env")) == "PWD=" + cwd);
  CHECK(base::contains(test::read(p / "settings"), "\"--only-agent\""));
  CHECK_FALSE(base::contains(test::read(p / "args"), "m-strong"));  // an Anthropic tier's model is not Gemini's
}
#endif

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
  base::set_env("KK_FAKE_OUT", p.path().string());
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
  CHECK_MESSAGE(base::contains(ticket, "Antigravity was started twice"), ticket);
  CHECK_MESSAGE(base::contains(ticket, "kk_agent_act are not available"), ticket);
  CHECK(models::McpQueue(p / ".karkas/mcp").waiting().empty());
}
