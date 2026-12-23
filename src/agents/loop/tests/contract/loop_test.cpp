#include <doctest/doctest.h>

#include "kk/agents/loop.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/text.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/types.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {
struct Host final : agents::IToolHost {
  int calls = 0;
  [[nodiscard]] std::vector<agents::Tool> tools() const override { return {{"read_file", "a file of the block", "{}"}, {"report", "ends the run", "{}"}}; }
  agents::ToolOutcome call(const agents::ToolCall& c) override {
    ++calls;
    if (c.name == "report") return {"reported", false, true};
    return {"file text", false, false};
  }
};

agents::AgentSpec spec() {
  agents::AgentSpec s;
  s.role = agents::Role::Worker;
  s.block = "stream.ring";
  s.tier = "cheap";
  s.system_text = "SYSTEM";
  s.context_text = "STABLE CONTEXT";
  s.task_text = "TASK";
  s.max_steps = 5;
  return s;
}
}  // namespace

TEST_CASE("loop: tool use until a terminal tool, prefix order and moving cache marker (9.4, 9.6)") {
  test::TempDir d{"loop"};
  auto cfg = test::test_config();
  test::ScriptedModel m;
  m.tool("read_file", {{"path", "impl/ring.cpp"}}, {100, 10, 1000, 0, 0});
  m.tool("read_file", {{"path", "api/ring.hpp"}}, {20, 10, 0, 0, 1000});
  m.tool("report", {{"status", "fixed"}, {"cause", "off by one"}}, {20, 30, 0, 0, 1100});
  agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
  Host host;
  auto r = runner.run(spec(), host);
  CHECK(r.outcome == "terminal");
  CHECK(r.terminal_tool == "report");
  CHECK(json::parse(r.terminal_input)["cause"] == "off by one");
  CHECK(r.steps == 3);
  CHECK(r.tokens.input == 140);
  CHECK(r.tokens.output == 50);
  CHECK(r.tokens.cache_write_5m == 1000);
  CHECK(r.tokens.cache_read == 2100);
  CHECK(r.cost > 0.0);
  REQUIRE(m.calls.size() == 3);
  const auto& first = m.calls[0].req;
  CHECK(first.tools.size() == 2);
  CHECK(first.system[0].cache);
  REQUIRE(first.messages[0].content.size() == 2);
  CHECK(first.messages[0].content[0].text == "STABLE CONTEXT");
  CHECK(first.messages[0].content[0].cache);
  CHECK(first.messages[0].content[1].text == "TASK");
  CHECK_FALSE(first.messages[0].content[1].cache);
  const auto& third = m.calls[2].req;
  REQUIRE(third.messages.size() == 5);
  CHECK(third.messages[1].role == "assistant");
  CHECK(third.messages[4].content.back().type == models::ContentBlock::Type::ToolResult);
  CHECK(third.messages[4].content.back().cache);
  // Journal: start, steps, end.
  auto j = test::read(d / ".karkas/runs" / r.journal);
  CHECK(base::contains(j, "\"type\":\"run_start\""));
  CHECK(base::contains(j, "\"kind\":\"tool\""));
  CHECK(base::contains(j, "\"type\":\"run_end\""));
  CHECK(base::contains(j, "\"outcome\":\"fixed\""));
}

TEST_CASE("loop: a client that sends empty lists of calls is told what is missing, and goes on (ADR 0090)") {
  test::TempDir d{"loop_empty"};
  auto cfg = test::test_config();
  cfg.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  auto s = spec();
  s.tier = "mcp_agy";
  {
    test::ScriptedModel m;
    m.text("Now I edit hud.js.");
    m.text("Wait, let me include the calls.");
    m.tool("read_file", {{"path", "x"}});
    m.text("Now the tests.");  // after a step that worked the count begins anew
    m.tool("report", {{"status", "fixed"}});
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto r = runner.run(s, host);
    CHECK(r.outcome == "terminal");
    CHECK(r.steps == 5);
    CHECK(base::contains(m.calls[1].req.messages.back().content.back().text, "`calls` was empty"));
  }
  {
    test::ScriptedModel m;
    for (int i = 0; i < 9; ++i) m.text("Done, I think.");
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto r = runner.run(s, host);
    CHECK(r.outcome == "end_turn");
    CHECK(r.steps == 5);
  }
}

TEST_CASE("loop: step limit, token budget, nudge and refusal") {
  test::TempDir d{"loop"};
  auto cfg = test::test_config();
  {
    test::ScriptedModel m;
    for (int i = 0; i < 10; ++i) m.tool("read_file", {{"path", "x"}});
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto s = spec();
    s.max_steps = 3;
    auto r = runner.run(s, host);
    CHECK(r.outcome == "max_steps");
    CHECK(r.steps == 3);
  }
  {
    test::ScriptedModel m;
    for (int i = 0; i < 10; ++i) m.tool("read_file", {{"path", "x"}}, {60000, 1000, 0, 0, 0});
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto s = spec();
    s.max_tokens = 100000;
    auto r = runner.run(s, host);
    CHECK(r.outcome == "budget");
    CHECK(r.steps == 2);
  }
  {
    // Cache reads count a tenth: 10 steps re-reading a 30k prefix stay under a 100k budget.
    test::ScriptedModel m;
    for (int i = 0; i < 9; ++i) m.tool("read_file", {{"path", "x"}}, {500, 300, 0, 0, 30000});
    m.tool("report", {{"status", "fixed"}});
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto s = spec();
    s.max_steps = 20;
    s.max_tokens = 100000;
    auto r = runner.run(s, host);
    CHECK(r.outcome == "terminal");
    CHECK(r.steps == 10);
  }
  {
    // No budget by default: only the steps limit a run.
    test::ScriptedModel m;
    for (int i = 0; i < 4; ++i) m.tool("read_file", {{"path", "x"}}, {900000, 90000, 0, 0, 0});
    m.tool("report", {{"status", "fixed"}});
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto s = spec();
    s.max_steps = 10;
    s.max_tokens = 0;
    auto r = runner.run(s, host);
    CHECK(r.outcome == "terminal");
  }
  {
    test::ScriptedModel m;
    m.text("I think it is fixed.");
    m.tool("report", {{"status", "fixed"}});
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    auto r = runner.run(spec(), host);
    CHECK(r.outcome == "terminal");
    CHECK(base::contains(test::ScriptedModel::request_text(m.calls[1].req), "Finish by calling one of your tools"));
  }
  {
    test::ScriptedModel m;
    m.then([](const models::Request&) {
      models::Response r;
      r.stop_reason = "refusal";
      return r;
    });
    agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
    Host host;
    CHECK(runner.run(spec(), host).outcome == "refusal");
  }
}

TEST_CASE("loop: a cloud model without a price never runs") {
  test::TempDir d{"loop"};
  auto cfg = test::test_config();
  cfg.prices.erase("m-cheap");
  test::ScriptedModel m;
  m.tool("report", {{"status", "fixed"}});
  agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
  Host host;
  auto r = runner.run(spec(), host);
  CHECK(r.outcome == "error");
  CHECK(base::contains(r.error, "no price"));
  CHECK(m.calls.empty());
}

TEST_CASE("loop: a stop request ends the run with outcome cancelled (ADR 0019)") {
  test::TempDir d{"loop"};
  auto cfg = test::test_config();
  test::ScriptedModel m;
  m.then([&](const models::Request&) {
    auto act = models::active_runs(d.path());
    REQUIRE(act.size() == 1);
    REQUIRE(models::request_stop(d.path(), act[0].journal));
    return test::tool_response("read_file", {{"path", "x"}});
  });
  m.tool("report", {{"status", "fixed"}});
  agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
  Host host;
  auto r = runner.run(spec(), host);
  CHECK(r.outcome == "cancelled");
  CHECK(r.steps == 1);
  CHECK(host.calls == 1);  // the tool of the step already answered still ran
  auto j = test::read(d / ".karkas/runs" / r.journal);
  CHECK(base::contains(j, "\"kind\":\"cancelled\""));
  CHECK(base::contains(j, "\"outcome\":\"cancelled\""));
  CHECK(models::active_runs(d.path()).empty());
}

TEST_CASE("loop: the last step is said, so the agent decides instead of reading on to the limit (ADR 0083)") {
  // The orchestrator of the platformer (Test_game, T-0006) read cards and statuses for all its 8 steps and ended
  // with no decision; the human had to press Continue.
  test::TempDir d{"loop"};
  auto cfg = test::test_config();
  test::ScriptedModel m;
  for (int i = 0; i < 10; ++i) m.tool("read_file", {{"path", "x"}});
  agents::AgentRunner runner(d.path(), cfg, m.factory(), nullptr);
  Host host;
  auto s = spec();
  s.max_steps = 3;
  auto r = runner.run(s, host);
  CHECK(r.outcome == "max_steps");
  REQUIRE(m.calls.size() == 3);
  auto said = [](const models::Request& req) {
    for (const auto& b : req.messages.back().content) {
      if (b.type == models::ContentBlock::Type::Text && base::contains(b.text, "last step")) return true;
    }
    return false;
  };
  CHECK_FALSE(said(m.calls[1].req));
  CHECK(said(m.calls[2].req));
  CHECK(m.calls[2].req.messages.back().content.front().type == models::ContentBlock::Type::ToolResult);  // results first
}

TEST_CASE("loop: an agent with one tool answers by its schema when the tier says so, one with more calls them (ADR 0097)") {
  struct One final : agents::IToolHost {
    [[nodiscard]] std::vector<agents::Tool> tools() const override { return {{"formula", "ends the run", R"({"type":"object"})", narrow}}; }
    agents::ToolOutcome call(const agents::ToolCall&) override { return {"taken", false, true}; }
    std::string narrow;
  };
  test::TempDir d{"loop"};
  auto cfg = test::test_config();
  test::ScriptedModel m;
  auto asked = [&](agents::IToolHost& host, const char* last) {
    m.tool(last, json::object());
    CHECK(agents::AgentRunner(d.path(), cfg, m.factory(), nullptr).run(spec(), host).outcome == "terminal");
    return m.calls.back().req.answer_schema_json;
  };
  One one;
  CHECK(asked(one, "formula").empty());
  cfg.models["cheap"].provider = "openai_compat";
  cfg.models["cheap"].answers = "schema";
  CHECK(asked(one, "formula") == R"({"type":"object"})");
  one.narrow = R"({"type":"object","additionalProperties":false})";
  CHECK(asked(one, "formula") == one.narrow);
  Host two;
  CHECK(asked(two, "report").empty());
}
