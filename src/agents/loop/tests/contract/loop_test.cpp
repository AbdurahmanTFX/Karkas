#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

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

// --- a conversation (docs/adr/0098) -----------------------------------------------------------------------------------

namespace {

// Somebody who answers in words, or looks something up first.
struct Talker final : agents::IToolHost {
  std::vector<std::string> heard;
  std::chrono::milliseconds works{0};
  bool others = false;  // the time a call takes is the work of others
  [[nodiscard]] std::vector<agents::Tool> tools() const override { return {{"look", "a look at the project", "{}"}}; }
  agents::ToolOutcome call(const agents::ToolCall&) override {
    std::this_thread::sleep_for(works);
    agents::ToolOutcome out{.content = "seen"};
    if (others) out.held = works;
    return out;
  }
  void said(const std::string& text) override { heard.push_back(text); }
};

agents::AgentSpec talk() {
  auto s = spec();
  s.role = agents::Role::Assistant;
  s.converses = true;
  return s;
}

models::Response words_and_look(const std::string& words) {
  auto r = test::tool_response("look", json::object());
  r.content.insert(r.content.begin(), models::ContentBlock::make_text(words));
  return r;
}

std::vector<std::string> texts(const models::Message& m) {
  std::vector<std::string> out = {m.role};
  for (const auto& b : m.content) out.push_back(b.text + (b.cache ? " [cache]" : ""));
  return out;
}

using Strings = std::vector<std::string>;

}  // namespace

TEST_CASE("loop: in a conversation words without a call are the answer and end the run (ADR 0098)") {
  test::TempDir d{"loop_talk"};
  auto cfg = test::test_config();
  cfg.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  for (const char* tier : {"cheap", "mcp_agy"}) {
    CAPTURE(tier);
    test::ScriptedModel m;
    m.text("Hello! What are we building?");
    Talker host;
    auto s = talk();
    s.tier = tier;
    auto r = agents::AgentRunner(d.path(), cfg, m.factory(), nullptr).run(s, host);
    CHECK(r.outcome == "answer");
    CHECK(r.steps == 1);
    CHECK(r.final_text == "Hello! What are we building?");
    CHECK(host.heard.empty());  // the answer itself is the result
    CHECK(m.calls[0].req.converses);
    auto j = test::read(d / ".karkas/runs" / r.journal);
    CHECK(base::contains(j, "\"outcome\":\"answer\""));
    CHECK(base::contains(j, "\"role\":\"assistant\""));
  }
  test::ScriptedModel m;
  m.tool("report", {{"status", "fixed"}});
  Host host;
  (void)agents::AgentRunner(d.path(), cfg, m.factory(), nullptr).run(spec(), host);
  CHECK_FALSE(m.calls[0].req.converses);  // any other agent still ends with its tool
}

TEST_CASE("loop: a conversation goes on from what was said before (ADR 0098)") {
  test::TempDir d{"loop_talk"};
  auto cfg = test::test_config();
  auto first = [&](std::vector<agents::Said> history, const std::string& context = "STABLE CONTEXT") {
    test::ScriptedModel m;
    m.text("ok");
    Talker host;
    auto s = talk();
    s.context_text = context;
    s.history = std::move(history);
    CHECK(agents::AgentRunner(d.path(), cfg, m.factory(), nullptr).run(s, host).outcome == "answer");
    return m.calls.at(0).req.messages;
  };
  {
    const auto m = first({});
    REQUIRE(m.size() == 1);
    CHECK(texts(m[0]) == Strings{"user", "STABLE CONTEXT [cache]", "TASK"});
  }
  {  // neighbours of one side are one message, the roles take turns, the mark stands where the old words end
    const auto m = first({{true, "a page about pigs?"}, {false, "Which pigs?"}, {true, "wild ones"}, {true, "and tame ones"}, {false, "Fine."}});
    REQUIRE(m.size() == 5);
    CHECK(texts(m[0]) == Strings{"user", "STABLE CONTEXT [cache]", "a page about pigs?"});
    CHECK(texts(m[1]) == Strings{"assistant", "Which pigs?"});
    CHECK(texts(m[2]) == Strings{"user", "wild ones", "and tame ones"});
    CHECK(texts(m[3]) == Strings{"assistant", "Fine. [cache]"});
    CHECK(texts(m[4]) == Strings{"user", "TASK"});
  }
  {  // a message that got no answer: the next one stands beside it
    const auto m = first({{false, "Hello."}, {true, "wait"}, {true, " \n"}});
    REQUIRE(m.size() == 3);
    CHECK(texts(m[1]) == Strings{"assistant", "Hello."});
    CHECK(texts(m[2]) == Strings{"user", "wait [cache]", "TASK"});
  }
  {  // an API wants the human to begin
    const auto m = first({{false, "Hello."}}, "");
    REQUIRE(m.size() == 3);
    CHECK(m[0].role == "user");
    CHECK_FALSE(base::trim(m[0].content.at(0).text).empty());
  }
}

TEST_CASE("loop: words next to a call are said at once, and what others worked is no time of the run (ADR 0098)") {
  test::TempDir d{"loop_talk"};
  auto cfg = test::test_config();
  for (const bool others : {true, false}) {
    CAPTURE(others);
    test::ScriptedModel m;
    m.then([](const models::Request&) { return words_and_look("Let me look."); });
    m.text("All is well.");
    Talker host;
    host.works = std::chrono::milliseconds(1050);
    host.others = others;
    auto s = talk();
    s.timeout = std::chrono::seconds(1);
    const auto r = agents::AgentRunner(d.path(), cfg, m.factory(), nullptr).run(s, host);
    CHECK(host.heard == Strings{"Let me look."});
    CHECK(r.outcome == (others ? "answer" : "timeout"));
    CHECK(r.final_text == (others ? "All is well." : "Let me look."));
  }
}

TEST_CASE("loop: an empty answer to the human is asked for once more, the last step asks for words (ADR 0098)") {
  test::TempDir d{"loop_talk"};
  auto cfg = test::test_config();
  auto run = [&](test::ScriptedModel& m, int max_steps = 5) {
    Talker host;
    auto s = talk();
    s.max_steps = max_steps;
    return agents::AgentRunner(d.path(), cfg, m.factory(), nullptr).run(s, host);
  };
  {
    test::ScriptedModel m;
    m.text("");
    m.text("Hello.");
    const auto r = run(m);
    CHECK(r.outcome == "answer");
    CHECK(r.final_text == "Hello.");
    CHECK(base::contains(m.calls[1].req.messages.back().content.back().text, "in words"));
    CHECK_FALSE(base::contains(m.calls[1].req.messages.back().content.back().text, "prose"));
  }
  {
    test::ScriptedModel m;
    m.text("");
    m.text(" \n");
    const auto r = run(m);
    CHECK(r.outcome == "end_turn");
    CHECK(r.steps == 2);
  }
  {  // cut while it thought: it goes on and answers the human, it need not call a tool
    test::ScriptedModel m;
    m.then([](const models::Request&) {
      models::Response r;
      r.stop_reason = "max_tokens";
      models::ContentBlock thought;
      thought.type = models::ContentBlock::Type::Other;
      thought.text = "pigs are";
      r.content.push_back(thought);
      return r;
    });
    m.text("Pigs are fine.");
    CHECK(run(m).final_text == "Pigs are fine.");
    const auto told = m.calls[1].req.messages.back().content.back().text;
    CHECK(base::contains(told, "pigs are"));
    CHECK_FALSE(base::contains(told, "one tool call"));
  }
  {  // cut in the middle of its words: they are the answer
    test::ScriptedModel m;
    m.then([](const models::Request&) {
      models::Response r;
      r.stop_reason = "max_tokens";
      r.content.push_back(models::ContentBlock::make_text("A long story"));
      return r;
    });
    const auto r = run(m);
    CHECK(r.outcome == "answer");
    CHECK(r.final_text == "A long story");
  }
  {
    test::ScriptedModel m;
    for (int i = 0; i < 3; ++i) m.tool("look", json::object());
    CHECK(run(m, 2).outcome == "max_steps");
    const auto last = m.calls[1].req.messages.back().content.back().text;
    CHECK(base::contains(last, "last step"));
    CHECK(base::contains(last, "the human"));
    CHECK_FALSE(base::contains(last, "dispatch"));
  }
}

TEST_CASE("loop: a conversation whose budget is used up is asked for its answer, not cut off (ADR 0098)") {
  for (const bool listens : {true, false}) {
    CAPTURE(listens);
    test::TempDir d;
    test::ScriptedModel m;
    Talker host;
    for (int i = 0; i < 3; ++i) m.then([](const models::Request&) { return words_and_look("Looking."); });
    if (listens) {
      m.text("This is what I know.");
    } else {
      m.then([](const models::Request&) { return words_and_look("One more."); });
    }
    auto s = talk();
    s.max_tokens = 300;  // a step takes 120
    const auto r = agents::AgentRunner(d.path(), test::test_config(), m.factory(), nullptr).run(s, host);
    CHECK(r.steps == 4);
    CHECK(r.outcome == (listens ? "answer" : "budget"));
    CHECK(r.final_text == (listens ? "This is what I know." : "One more."));
    REQUIRE(m.calls.size() == 4);
    CHECK_FALSE(base::contains(m.calls[2].req.messages.back().content.back().text, "last step"));
    CHECK(base::contains(m.calls[3].req.messages.back().content.back().text, "last step"));
  }
}
