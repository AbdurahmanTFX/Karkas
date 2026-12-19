#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/clients.hpp"
#include "kk/llm/connect_api.hpp"
#include "kk/llm/connect_client.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/health.hpp"
#include "kk/llm/presets.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/llm/mcp_queue.hpp"
#include "kk/llm/turn_json.hpp"
#include "kk/llm/factory.hpp"
#include "kk/llm/provider.hpp"
#include "kk/test/support.hpp"
#include "kk/test/http.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;
#include "kk/llm/hub.hpp"

TEST_CASE("mcp bridge: a client's answer becomes the tool calls the engine reads (ADR 0024)") {
  auto r = llm::turn_response(
      R"({"text": "reading first", "calls": [{"name": "read_file", "input": {"path": "impl/a.cpp"}}, {"name": "report", "input": "{\"status\":\"fixed\"}"}]})",
      "run-x-001", "claude-haiku-5-5");
  REQUIRE(r);
  CHECK(r->stop_reason == "tool_use");
  CHECK(r->text() == "reading first");
  CHECK(r->usage.output_tokens == 0);  // a subscription: no tokens to bill
  auto uses = r->tool_uses();
  REQUIRE(uses.size() == 2);
  CHECK(uses[0]->name == "read_file");
  CHECK(json::parse(uses[0]->input_json)["path"] == "impl/a.cpp");
  CHECK(json::parse(uses[1]->input_json)["status"] == "fixed");  // input sent as text is read too
  CHECK(uses[0]->id != uses[1]->id);
  CHECK(uses[0]->id.find('.') == std::string::npos);
  auto t = llm::turn_response(R"({"text": "no tools"})", "x", "m");
  REQUIRE(t);
  CHECK(t->stop_reason == "end_turn");
  CHECK_FALSE(llm::turn_response("[1,2]", "x", "m"));
}

TEST_CASE("mcp bridge: a request waits in the queue until the client answers it") {
  test::TempDir d{"mcpq"};
  llm::McpBridgeProvider provider(d.path() / "mcp", 20);
  llm::Request req;
  req.model = "claude-haiku-5-5";
  req.system = {llm::ContentBlock::make_text("You are a worker.")};
  req.tools = {{"report", "ends the run", R"({"type":"object","properties":{"status":{"type":"string"}}})", false}};
  req.messages = {{"user", {llm::ContentBlock::make_text("Fix the ring.")}}};
  req.meta_json = R"({"journal": "20261112-1-worker-ring.jsonl", "ticket": "T-0001", "role": "worker", "block": "ring", "tier": "cheap", "subagent": "karkas-cheap"})";
  std::thread client([&] {
    llm::McpQueue q(d.path() / "mcp");
    for (int i = 0; i < 200; ++i) {
      auto w = q.waiting();
      if (!w.empty()) {
        CHECK(w[0].run == "20261112-1-worker-ring.jsonl");
        CHECK(w[0].ticket == "T-0001");
        CHECK(w[0].subagent == "karkas-cheap");
        CHECK(w[0].id == "20261112-1-worker-ring-001");
        auto text = q.request(w[0].id);
        REQUIRE(text);
        CHECK(core::contains(*text, "Fix the ring."));
        CHECK(core::contains(*text, "You are a worker."));
        REQUIRE(q.answer(w[0].id, R"({"calls": [{"name": "report", "input": {"status": "fixed"}}]})"));
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  });
  auto resp = provider.send(req);
  client.join();
  REQUIRE(resp);
  REQUIRE(resp->tool_uses().size() == 1);
  CHECK(resp->tool_uses()[0]->name == "report");
  CHECK(llm::McpQueue(d.path() / "mcp").waiting().empty());  // the turn's files are gone
}

TEST_CASE("mcp bridge: the tokens of a turn are estimated from its text, a written file is no five-fold thinking (ADR 0090)") {
  test::TempDir d{"mcpq_usage"};
  // The turn of a worker that wrote a file of 44,507 characters in one answer.
  test::write(d / "mcp/traffic/R.jsonl",
              "{\"turn\":\"R-001\",\"shown\":3500,\"whole\":true}\n{\"turn\":\"R-001\",\"answer\":44507}\n");
  llm::McpBridgeProvider provider(d.path() / "mcp", 20);
  llm::Request req;
  req.model = "Antigravity";
  req.messages = {{"user", {llm::ContentBlock::make_text("Write it.")}}};
  req.meta_json = R"({"journal": "R.jsonl"})";
  std::thread client([&] {
    llm::McpQueue q(d.path() / "mcp");
    for (int i = 0; i < 200 && q.waiting().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(q.answer("R-001", R"({"calls": [{"name": "report", "input": {"status": "done"}}]})"));
  });
  auto resp = provider.send(req);
  client.join();
  REQUIRE(resp);
  CHECK(resp->usage.output_tokens > 20000);
  CHECK(resp->usage.output_tokens < 26000);  // it was 63,581: two such answers ended a run on its budget of 150,000
  const auto written = resp->usage.cache_write_tokens - resp->usage.output_tokens;  // what it was shown, and the session's own context
  CHECK(written >= 2990);
  CHECK(written <= 3010);
}
