#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>

#include <nlohmann/json.hpp>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/llm/provider.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

std::filesystem::path cassette(const char* name) { return test::fixture("llm") / name; }

struct Sleeps {
  std::vector<long long> ms;
  llm::RetryPolicy policy() {
    llm::RetryPolicy p;
    p.jitter = false;
    p.sleep = [this](std::chrono::milliseconds d) { ms.push_back(d.count()); };
    return p;
  }
};

llm::AnthropicOptions opts(Sleeps& s) {
  llm::AnthropicOptions o;
  o.api_key = "sk-test-secret";
  o.retry = s.policy();
  return o;
}

llm::Request simple_request() {
  llm::Request r;
  r.model = "claude-haiku-5-5";
  r.max_tokens = 1000;
  r.system = {llm::ContentBlock::make_text("You are the WORKER.", true)};
  r.messages = {{"user", {llm::ContentBlock::make_text("hi")}}};
  return r;
}

// Captures requests and answers with scripted responses.
struct Capture final : llm::IHttpTransport {
  std::vector<llm::HttpRequest> seen;
  std::vector<llm::HttpResponse> answers;
  kk::Result<llm::HttpResponse> post(const llm::HttpRequest& r) override {
    seen.push_back(r);
    if (answers.empty()) return llm::HttpResponse{200, {}, R"({"type":"message","content":[],"stop_reason":"end_turn","usage":{}})"};
    auto a = answers.front();
    answers.erase(answers.begin());
    return a;
  }
};

}  // namespace

TEST_CASE("llm: plain text response and usage (replay)") {
  Sleeps s;
  llm::ReplayTransport t(cassette("text.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->text() == "Hello from the ring.");
  CHECK(r->stop_reason == "end_turn");
  CHECK(r->usage.input_tokens == 12);
  CHECK(r->usage.output_tokens == 6);
  CHECK(r->usage.cache_write_tokens == 2048);
  CHECK(r->usage.cache_read_tokens == 0);
  CHECK(r->http_attempts == 1);
  CHECK(s.ms.empty());
}

TEST_CASE("llm: tool use response keeps raw blocks for verbatim replay") {
  Sleeps s;
  llm::ReplayTransport t(cassette("tool_use.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE(r);
  CHECK(r->stop_reason == "tool_use");
  REQUIRE(r->tool_uses().size() == 1);
  const auto* tu = r->tool_uses()[0];
  CHECK(tu->id == "toolu_01");
  CHECK(tu->name == "read_file");
  CHECK(json::parse(tu->input_json)["path"] == "impl/ring.cpp");
  CHECK(r->content[0].type == llm::ContentBlock::Type::Other);  // thinking block
  CHECK(r->usage.cache_read_tokens == 1900);

  // The assistant turn goes back unchanged, with the tool result in the next user turn.
  llm::Request next = simple_request();
  next.messages.push_back({"assistant", r->content});
  next.messages.push_back({"user", {llm::ContentBlock::make_tool_result("toolu_01", "int x;", false)}});
  auto body = json::parse(llm::AnthropicProvider::request_json(next));
  const auto& asst = body["messages"][1]["content"];
  CHECK(asst[0]["type"] == "thinking");
  CHECK(asst[0]["signature"] == "sig-abc");
  CHECK(asst[2]["input"]["path"] == "impl/ring.cpp");
  const auto& tr = body["messages"][2]["content"][0];
  CHECK(tr["type"] == "tool_result");
  CHECK(tr["tool_use_id"] == "toolu_01");
  CHECK(tr["content"] == "int x;");
  CHECK_FALSE(tr.contains("is_error"));
}

TEST_CASE("llm: 429 honours retry-after, then succeeds") {
  Sleeps s;
  llm::ReplayTransport t(cassette("retry_429.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE(r);
  CHECK(r->http_attempts == 2);
  CHECK(s.ms == std::vector<long long>{2000});
}

TEST_CASE("llm: 500, 529 and a transport error are retried with exponential backoff") {
  Sleeps s;
  llm::ReplayTransport t(cassette("retry_5xx.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE(r);
  CHECK(r->http_attempts == 4);
  CHECK(s.ms == std::vector<long long>{1000, 2000, 4000});
}

TEST_CASE("llm: 400 is not retried") {
  Sleeps s;
  llm::ReplayTransport t(cassette("bad_request.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE_FALSE(r);
  CHECK(core::contains(r.error().message, "invalid_request_error"));
  CHECK(core::contains(r.error().message, "messages: field required"));
  CHECK(t.remaining() == 1);
  CHECK(s.ms.empty());
}

TEST_CASE("llm: persistent 529 gives up after 5 attempts") {
  Sleeps s;
  llm::ReplayTransport t(cassette("overloaded.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE_FALSE(r);
  CHECK(core::contains(r.error().message, "529"));
  CHECK(s.ms.size() == 4);
  CHECK(t.remaining() == 1);
}

TEST_CASE("llm: request shape - headers, cache markers, no sampling parameters") {
  Sleeps s;
  Capture cap;
  llm::AnthropicProvider p(cap, opts(s));
  llm::Request r = simple_request();
  r.cache_ttl = "1h";
  r.effort = "medium";
  r.fallbacks = "default";
  r.tools = {{"read_file", "Read a file", R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})", false}};
  for (int i = 0; i < 6; ++i) r.messages.push_back({i % 2 == 0 ? "assistant" : "user", {llm::ContentBlock::make_text("m", true)}});
  REQUIRE(p.send(r));
  REQUIRE(cap.seen.size() == 1);
  const auto& h = cap.seen[0];
  CHECK(h.url == "https://api.anthropic.com/v1/messages");
  auto header = [&](const std::string& k) {
    for (const auto& [n, v] : h.headers) {
      if (n == k) return v;
    }
    return std::string();
  };
  CHECK(header("anthropic-version") == "2026-10-21");
  CHECK(header("x-api-key") == "sk-test-secret");
  CHECK(header("anthropic-beta") == "server-side-fallback-2026-07-01");
  auto body = json::parse(h.body);
  CHECK(body["model"] == "claude-haiku-5-5");
  CHECK(body["max_tokens"] == 1000);
  CHECK_FALSE(body.contains("temperature"));
  CHECK_FALSE(body.contains("top_p"));
  CHECK_FALSE(body.contains("top_k"));
  CHECK(body["output_config"]["effort"] == "medium");
  CHECK(body["fallbacks"] == "default");
  CHECK(body["tools"][0]["input_schema"]["required"][0] == "path");
  CHECK(body["system"][0]["cache_control"]["type"] == "ephemeral");
  CHECK(body["system"][0]["cache_control"]["ttl"] == "1h");
  int marks = 0;
  auto count = [&](const json& blocks) {
    for (const auto& b : blocks) marks += b.contains("cache_control") ? 1 : 0;
  };
  count(body["system"]);
  for (const auto& m : body["messages"]) count(m["content"]);
  CHECK(marks == 4);  // first kept, the last three moved forward
  CHECK(body["messages"].back()["content"][0].contains("cache_control"));
  CHECK_FALSE(body["messages"][1]["content"][0].contains("cache_control"));
}

TEST_CASE("llm: missing API key fails before any request") {
  Capture cap;
  llm::AnthropicOptions o;
  llm::AnthropicProvider p(cap, o);
  auto r = p.send(simple_request());
  REQUIRE_FALSE(r);
  CHECK(r.error().message == "ANTHROPIC_API_KEY is not set");
  CHECK(cap.seen.empty());
}

TEST_CASE("llm: count_tokens endpoint") {
  Sleeps s;
  llm::ReplayTransport t(cassette("count.jsonl"));
  llm::AnthropicProvider p(t, opts(s));
  auto n = p.count_tokens(simple_request());
  REQUIRE(n);
  CHECK(*n == 731);
  auto body = json::parse(t.requests().at(0));
  CHECK_FALSE(body.contains("max_tokens"));
}

TEST_CASE("llm: OpenAI-compatible translation") {
  Sleeps s;
  llm::ReplayTransport t(cassette("openai.jsonl"));
  llm::OpenAIOptions o;
  o.retry = s.policy();
  llm::OpenAICompatProvider p(t, o);
  llm::Request r = simple_request();
  r.model = "qwen";
  r.tools = {{"report", "Finish", R"({"type":"object","properties":{"status":{"type":"string"}}})", false}};
  llm::ContentBlock tu;
  tu.type = llm::ContentBlock::Type::ToolUse;
  tu.id = "call_0";
  tu.name = "read_file";
  tu.input_json = R"({"path":"a"})";
  r.messages.push_back({"assistant", {llm::ContentBlock::make_text("reading"), tu}});
  r.messages.push_back({"user", {llm::ContentBlock::make_tool_result("call_0", "file text", true)}});
  auto resp = p.send(r);
  REQUIRE_MESSAGE(resp, (resp ? "" : resp.error().str()));
  CHECK(resp->stop_reason == "tool_use");
  REQUIRE(resp->tool_uses().size() == 1);
  CHECK(resp->tool_uses()[0]->name == "report");
  CHECK(json::parse(resp->tool_uses()[0]->input_json)["status"] == "done");
  CHECK(resp->usage.input_tokens == 60);
  CHECK(resp->usage.cache_read_tokens == 40);
  auto body = json::parse(t.requests().at(0));
  CHECK(body["messages"][0]["role"] == "system");
  CHECK(body["messages"][2]["tool_calls"][0]["function"]["name"] == "read_file");
  CHECK(body["messages"][3]["role"] == "tool");
  CHECK(body["messages"][3]["content"] == "ERROR: file text");
  CHECK(body["tools"][0]["type"] == "function");
}

TEST_CASE("llm: recording never writes the API key") {
  test::TempDir d{"rec"};
  Capture cap;
  cap.answers.push_back({200, {{"request-id", "req_1"}}, R"({"type":"message","content":[{"type":"text","text":"x"}],"stop_reason":"end_turn","usage":{"input_tokens":1,"output_tokens":1}})"});
  llm::RecordingTransport rec(cap, d / "c.jsonl");
  Sleeps s;
  llm::AnthropicProvider p(rec, opts(s));
  REQUIRE(p.send(simple_request()));
  auto text = test::read(d / "c.jsonl");
  CHECK_FALSE(core::contains(text, "sk-test-secret"));
  CHECK(core::contains(text, "anthropic-version"));
  // The recording replays.
  llm::ReplayTransport replay(d / "c.jsonl", true);
  llm::AnthropicProvider p2(replay, opts(s));
  auto r = p2.send(simple_request());
  REQUIRE(r);
  CHECK(r->text() == "x");
  // Strict replay rejects a different request.
  llm::ReplayTransport strict(d / "c.jsonl", true);
  llm::AnthropicProvider p3(strict, opts(s));
  auto other = simple_request();
  other.max_tokens = 5;
  CHECK_FALSE(p3.send(other));
}

core::ModelTier tier(std::string provider, std::string model, std::string base) {
  core::ModelTier t;
  t.provider = std::move(provider);
  t.model = std::move(model);
  t.base_url = std::move(base);
  return t;
}

TEST_CASE("llm: provider factory and fallback families") {
  core::Config cfg;
  Capture cap;
  auto bad = llm::make_provider(tier("anthropic", "", ""), cfg, cap);
  CHECK_FALSE(bad);
  auto unknown = llm::make_provider(tier("gemini", "x", ""), cfg, cap);
  CHECK_FALSE(unknown);
  auto local = llm::make_provider(tier("openai_compat", "qwen", "http://localhost:11434/v1"), cfg, cap);
  REQUIRE(local);
  CHECK((*local)->name() == "openai_compat");
  CHECK(llm::supports_default_fallback("claude-opus-5-5"));
  CHECK(llm::supports_default_fallback("claude-sonnet-5-5"));
  CHECK_FALSE(llm::supports_default_fallback("claude-haiku-5-5"));
}

TEST_CASE("llm: a stopped agent does not retry (ADR 0019)") {
  int calls = 0;
  llm::RetryPolicy p;
  p.jitter = false;
  p.sleep = [](std::chrono::milliseconds) { core::request_cancel(); };  // the user stops during the back-off
  auto r = llm::with_retries(p, [&]() -> kk::Result<llm::HttpResponse> {
    ++calls;
    return llm::HttpResponse{529, {}, "overloaded"};
  });
  core::reset_cancel();
  CHECK(calls == 1);
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  // A cancelled transport error is never retried either.
  calls = 0;
  auto r2 = llm::with_retries(p, [&]() -> kk::Result<llm::HttpResponse> {
    ++calls;
    return kk::fail("cancelled", "stopped by the user");
  });
  CHECK(calls == 1);
  CHECK_FALSE(r2);
}

TEST_CASE("llm: invalid UTF-8 in a request is replaced, never thrown (both providers)") {
  // A Cyrillic letter cut after its lead byte, as a source file in another encoding would give.
  std::string broken = "card \xD0 end";
  llm::Request req = simple_request();
  req.messages.push_back({"user", {llm::ContentBlock::make_text(broken)}});
  std::string a;
  std::string o;
  CHECK_NOTHROW(a = llm::AnthropicProvider::request_json(req));
  CHECK_NOTHROW(o = llm::OpenAICompatProvider::request_json(req));
  // The body stays valid JSON; the bad byte became U+FFFD.
  CHECK(core::contains(json::parse(a).dump(), "card \xEF\xBF\xBD end"));
  CHECK(core::contains(json::parse(o).dump(), "card \xEF\xBF\xBD end"));
}

TEST_CASE("llm: OpenAI-compatible reasoning effort and DeepSeek reasoning_content (ADR 0020)") {
  llm::Request r = simple_request();
  r.model = "deepseek-v4-pro";
  CHECK_FALSE(json::parse(llm::OpenAICompatProvider::request_json(r)).contains("reasoning_effort"));
  r.effort = "low";
  CHECK(json::parse(llm::OpenAICompatProvider::request_json(r))["reasoning_effort"] == "low");
  auto resp = llm::OpenAICompatProvider::parse_response(
      R"({"id":"x","model":"deepseek-v4-pro","choices":[{"finish_reason":"tool_calls","message":{"role":"assistant",)"
      R"("content":"","reasoning_content":"think first","tool_calls":[{"id":"c1","type":"function","function":)"
      R"({"name":"report","arguments":"{\"status\":\"done\"}"}}]}}],"usage":{"prompt_tokens":100,"completion_tokens":50,)"
      R"("prompt_tokens_details":{"cached_tokens":60},"completion_tokens_details":{"reasoning_tokens":40}}})");
  REQUIRE_MESSAGE(resp, (resp ? "" : resp.error().str()));
  CHECK(resp->usage.reasoning_tokens == 40);
  CHECK(resp->usage.output_tokens == 50);
  CHECK(resp->usage.input_tokens == 40);
  REQUIRE(resp->content.size() == 2);
  CHECK(resp->content[0].type == llm::ContentBlock::Type::Other);
  CHECK(json::parse(resp->content[0].raw_json)["text"] == "think first");
  REQUIRE(resp->tool_uses().size() == 1);
  // Not sent back (the API drops earlier reasoning): the assistant turn carries the tool call only.
  r.messages.push_back({"assistant", resp->content});
  auto body = json::parse(llm::OpenAICompatProvider::request_json(r));
  const auto& a = body["messages"].back();
  CHECK_FALSE(a.contains("reasoning_content"));
  CHECK(a["tool_calls"][0]["function"]["name"] == "report");
}

TEST_CASE("llm: an assistant turn of reasoning only is not sent (the API refuses it with HTTP 400)") {
  llm::Request r = simple_request();
  r.model = "deepseek-v4-pro";
  llm::ContentBlock thought;
  thought.type = llm::ContentBlock::Type::Other;
  thought.text = "long thinking cut at the limit";
  thought.raw_json = R"({"type":"reasoning","text":"long thinking cut at the limit"})";
  r.messages.push_back({"assistant", {thought}});
  r.messages.push_back({"user", {llm::ContentBlock::make_text("decide now")}});
  auto body = json::parse(llm::OpenAICompatProvider::request_json(r));
  for (const auto& m : body["messages"]) CHECK(m["role"] != "assistant");
  CHECK(body["messages"].back()["content"] == "decide now");
}

namespace {
// A tool result with one picture (the designer's screenshot, ADR 0093): "ABC" as its bytes.
llm::Request picture_request() {
  llm::Request r = simple_request();
  llm::ContentBlock tu;
  tu.type = llm::ContentBlock::Type::ToolUse;
  tu.id = "call_0";
  tu.name = "screenshot";
  tu.input_json = "{}";
  r.messages.push_back({"assistant", {tu}});
  auto res = llm::ContentBlock::make_tool_result("call_0", "screenshot 1 (390x844)");
  res.images.push_back({"image/png", "QUJD", "/p/.karkas/design/T-0001/1-1-390x844.png"});
  r.messages.push_back({"user", {res}});
  return r;
}
}  // namespace

TEST_CASE("llm: a picture of a tool result goes to the Claude API as an image block (ADR 0093)") {
  auto body = json::parse(llm::AnthropicProvider::request_json(picture_request()));
  const auto& c = body["messages"][2]["content"][0];
  CHECK(c["type"] == "tool_result");
  REQUIRE(c["content"].is_array());
  CHECK(c["content"][0]["type"] == "text");
  CHECK(c["content"][0]["text"] == "screenshot 1 (390x844)");
  CHECK(c["content"][1]["type"] == "image");
  CHECK(c["content"][1]["source"]["type"] == "base64");
  CHECK(c["content"][1]["source"]["media_type"] == "image/png");
  CHECK(c["content"][1]["source"]["data"] == "QUJD");
  // Without a picture the content stays a string.
  auto plain = json::parse(llm::AnthropicProvider::request_json(simple_request()));
  CHECK(plain["messages"][0]["content"][0]["type"] == "text");
}

TEST_CASE("llm: a picture of a tool result goes to an OpenAI-compatible API in a user message after the tool message (ADR 0093)") {
  auto body = json::parse(llm::OpenAICompatProvider::request_json(picture_request()));
  const auto& msgs = body["messages"];
  REQUIRE(msgs.size() == 5);
  CHECK(msgs[3]["role"] == "tool");
  CHECK(msgs[3]["content"] == "screenshot 1 (390x844)");
  CHECK(msgs[4]["role"] == "user");
  REQUIRE(msgs[4]["content"].is_array());
  CHECK(msgs[4]["content"][0]["type"] == "text");
  CHECK(msgs[4]["content"][1]["type"] == "image_url");
  CHECK(msgs[4]["content"][1]["image_url"]["url"] == "data:image/png;base64,QUJD");
}

TEST_CASE("mcp bridge: a picture of a tool result is named by its file, not carried (ADR 0093)") {
  auto body = json::parse(llm::turn_request_json(picture_request(), "t-1"));
  const auto& c = body["messages"][2]["content"][0];
  CHECK(c["type"] == "tool_result");
  REQUIRE(c["images"].size() == 1);
  CHECK(c["images"][0]["path"] == "/p/.karkas/design/T-0001/1-1-390x844.png");
  CHECK(c["images"][0]["media_type"] == "image/png");
  CHECK_FALSE(c["images"][0].contains("data"));
}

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

TEST_CASE("llm: list prices by the name a client gives its model, and the model a client runs (ADR 0090)") {
  for (const char* name : {"Gemini Helium (High)", "gemini-helium-high", "gemini-helium"}) {
    auto p = llm::list_price(name);
    REQUIRE_MESSAGE(p, name);
    CHECK(p->input == doctest::Approx(1.5));
    CHECK(p->output == doctest::Approx(7.5));
    CHECK(p->cache_read == doctest::Approx(0.075));
  }
  REQUIRE(llm::list_price("Gemini Neon (XHigh)"));
  CHECK(llm::list_price("Gemini Neon (XHigh)")->input == llm::list_price("gemini-4-neon-low")->input);
  REQUIRE(llm::list_price("Claude Opus 5.5 (High)"));
  CHECK(llm::list_price("Claude Opus 5.5 (High)")->output == llm::list_price("claude-opus-5-5")->output);
  CHECK_FALSE(llm::list_price("Orchestrator (Neon)"));
  CHECK_FALSE(llm::list_price("Antigravity"));
  CHECK_FALSE(llm::list_price(""));

  test::TempDir home{"agy_home"};
  llm::DiscoverOptions opts;
  opts.home = home.path();
  CHECK(llm::client_model("agy", opts).empty());
  test::write(home / ".gemini/antigravity-cli/settings.json", R"J({"colorScheme": "dark", "model": "Gemini Helium (High)"})J");
  CHECK(llm::client_model("agy", opts) == "Gemini Helium (High)");
  CHECK(llm::client_model("cursor", opts).empty());
  CHECK(llm::client_model("codex", opts).empty());
  test::write(home / ".codex/config.toml", "# model = \"old\"\nmodel = \"gpt-5.5\"\n[profiles.x]\nmodel = \"other\"\n");
  CHECK(llm::client_model("codex", opts) == "gpt-5.5");
}

TEST_CASE("llm: CurlTransport bounds HTTP response body size and cleans up handles across threads") {
  std::string body;
  CHECK(llm::CurlTransport::append_body_chunk(body, "hello", 8));
  CHECK(llm::CurlTransport::append_body_chunk(body, "!", 8));
  CHECK(body == "hello!");
  CHECK_FALSE(llm::CurlTransport::append_body_chunk(body, "toolong", 8));
  CHECK(body == "hello!");
  CHECK(llm::CurlTransport::append_body_chunk(body, "12", 8));
  CHECK(body == "hello!12");
  CHECK_FALSE(llm::CurlTransport::append_body_chunk(body, "3", 8));

#ifndef _WIN32  // the libcurl built for Windows speaks HTTP(S) only: no file:// (docs/adr/0046)
  // Verify end-to-end libcurl write callback cap on a local file:// URL and thread-safe handle cleanup.
  test::TempDir d{"curl_cap"};
  test::write(d / "big.txt", std::string(1024, 'A'));
  auto transport = std::make_unique<llm::CurlTransport>();
  {
    llm::HttpRequest req;
    req.url = "file://" + (d / "big.txt").string();
    req.max_response_bytes = 64;
    auto r = transport->post(req);
    REQUIRE_FALSE(r);
    CHECK(core::contains(r.error().message, "exceeds maximum size"));
  }
  std::vector<std::thread> workers;
  for (int i = 0; i < 4; ++i) {
    workers.emplace_back([&] {
      llm::HttpRequest req;
      req.url = "file://" + (d / "big.txt").string();
      req.max_response_bytes = 2048;
      auto r = transport->post(req);
      CHECK(r.has_value());
      if (r) CHECK(r->body.size() == 1024);
    });
  }
  for (auto& w : workers) w.join();
  transport.reset();
#endif
}

namespace {
struct FakeGetTransport final : llm::IHttpTransport {
  std::map<std::string, llm::HttpResponse> responses;
  std::vector<std::string> requested_urls;
  kk::Result<llm::HttpResponse> post(const llm::HttpRequest&) override { return kk::fail("http", "unexpected POST"); }
  kk::Result<llm::HttpResponse> get(const llm::HttpRequest& req) override {
    requested_urls.push_back(req.url);
    auto it = responses.find(req.url);
    if (it == responses.end()) return kk::fail("http", "connection refused");
    return it->second;
  }
};
}  // namespace

TEST_CASE("discover: detects API keys, local servers and MCP clients without network") {
  test::TempDir tmp{"disc"};
  auto home = tmp.path() / "home";
  auto cfg_home = tmp.path() / "cfg";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(home / ".cursor");
  std::filesystem::create_directories(proj);

  FakeGetTransport http;
  http.responses["http://127.0.0.1:11434/api/tags"] = {
      200, {}, R"({"models":[{"name":"nomic-embed-text"},{"name":"qwen2.5-coder:7b"},{"name":"qwen2.5-coder:32b"}]})"};
  http.responses["http://127.0.0.1:1234/v1/models"] = {
      200, {}, R"({"data":[{"id":"deepseek-r1-distill-qwen-14b"}]})"};

  std::map<std::string, std::string> env = {{"DEEPSEEK_API_KEY", "sk-fake"}, {"GOOGLE_API_KEY", "gk-fake"}};
  std::map<std::string, std::string> exes = {{"ollama", "/usr/bin/ollama"}, {"agy", "/usr/bin/agy"}};

  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.http = &http;
  opts.home = home;
  opts.config_home = cfg_home;
  opts.get_env = [&](std::string_view k) -> std::optional<std::string> {
    auto it = env.find(std::string(k));
    return it == env.end() ? std::nullopt : std::optional<std::string>(it->second);
  };
  opts.find_exe = [&](const std::string& name) -> std::string {
    auto it = exes.find(name);
    return it == exes.end() ? "" : it->second;
  };

  auto res = llm::discover(opts);
  CHECK_FALSE(res.has_claude_code());
  REQUIRE(res.best_api() != nullptr);
  CHECK(res.best_api()->preset_id == "deepseek");  // cloud key takes priority over local
  CHECK(res.best_api()->ready);
  CHECK(res.best_api()->api_key_env == "DEEPSEEK_API_KEY");

  const auto* gemini = res.find_api("gemini");
  REQUIRE(gemini != nullptr);
  CHECK(gemini->ready);
  CHECK(gemini->api_key_env == "GOOGLE_API_KEY");  // alternate env var matched

  const auto* ollama = res.find_api("ollama");
  REQUIRE(ollama != nullptr);
  CHECK(ollama->ready);
  CHECK(ollama->models.size() == 3);
  CHECK(ollama->default_strong == "qwen2.5-coder:32b");  // ignores nomic-embed-text, picks largest coder
  CHECK(ollama->default_cheap == "qwen2.5-coder:7b");

  const auto* lms = res.find_api("lmstudio");
  REQUIRE(lms != nullptr);
  CHECK(lms->ready);
  CHECK(lms->default_strong == "deepseek-r1-distill-qwen-14b");

  const auto* agy = res.find_client("agy");
  REQUIRE(agy != nullptr);
  CHECK(agy->found);
  CHECK(agy->binary == "/usr/bin/agy");

  const auto* cursor = res.find_client("cursor");
  REQUIRE(cursor != nullptr);
  CHECK(cursor->found);  // found via ~/.cursor directory
  CHECK_FALSE(cursor->connected);

  const auto* claude = res.find_client("claude");
  REQUIRE(claude != nullptr);
  CHECK_FALSE(claude->found);
}

TEST_CASE("discover: apply_api_preset writes tiers, prices, resets stale fields, and passes load_config") {
  test::TempDir tmp{"apply_preset"};
  test::write(tmp.path() / "karkas.toml", "[project]\nlang = \"cpp\"\n[agents]\nmode = \"mcp\"\n");

  auto ds = llm::api_from_preset("deepseek");
  REQUIRE(ds);
  auto msg = llm::apply_api_preset(tmp.path(), *ds);
  REQUIRE_MESSAGE(msg, (msg ? "" : msg.error().str()));

  auto cfg = core::load_config(tmp.path());
  REQUIRE_MESSAGE(cfg, (cfg ? "" : cfg.error().str()));
  CHECK(cfg->agents_mode == "api");
  REQUIRE(cfg->tier("strong") != nullptr);
  CHECK(cfg->tier("strong")->provider == "openai_compat");
  CHECK(cfg->tier("strong")->model == "deepseek-reasoner");
  CHECK(cfg->tier("strong")->base_url == "https://api.deepseek.com/v1");
  CHECK(cfg->tier("strong")->api_key_env == "DEEPSEEK_API_KEY");
  CHECK(cfg->prices.contains("deepseek-reasoner"));
  CHECK(cfg->prices.contains("deepseek-chat"));

  // Switching to Anthropic clears base_url and api_key_env cleanly.
  auto anth = llm::api_from_preset("anthropic");
  REQUIRE(anth);
  REQUIRE(llm::apply_api_preset(tmp.path(), *anth));
  auto cfg2 = core::load_config(tmp.path());
  REQUIRE(cfg2);
  REQUIRE(cfg2->tier("strong") != nullptr);
  CHECK(cfg2->tier("strong")->provider == "anthropic");
  CHECK(cfg2->tier("strong")->base_url.empty());
  CHECK(cfg2->tier("strong")->api_key_env.empty());
  CHECK(cfg2->prices.contains("claude-opus-5-5"));
}

TEST_CASE("discover: connect_mcp_client merges client configs safely and sets mode mcp") {
  test::TempDir tmp{"connect_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj / ".cursor");
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // Existing unrelated server in .cursor/mcp.json must be preserved.
  test::write(proj / ".cursor" / "mcp.json", R"({"mcpServers":{"other":{"command":"foo"}}})");

  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };

  auto r = llm::connect_mcp_client(proj, "cursor", env);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->config_file == proj / ".cursor" / "mcp.json");
  auto j = json::parse(test::read(r->config_file));
  CHECK(j["mcpServers"].contains("other"));
  CHECK(j["mcpServers"]["karkas"]["command"] == "/usr/local/bin/karkas");
  // A config read by one client names it: that server takes only the turns meant for Cursor or for any client (ADR 0056).
  CHECK(j["mcpServers"]["karkas"]["args"] == json::array({"--project", proj.string(), "mcp", "--client", "cursor"}));

  auto cfg = core::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->agents_mode == "mcp");

  // VS Code uses top-level "servers" key.
  auto rv = llm::connect_mcp_client(proj, "vscode", env);
  REQUIRE(rv);
  auto jv = json::parse(test::read(proj / ".vscode" / "mcp.json"));
  CHECK(jv["servers"]["karkas"]["type"] == "stdio");

  // Codex uses TOML [mcp_servers.karkas].
  auto rc = llm::connect_mcp_client(proj, "codex", env);
  REQUIRE(rc);
  auto ct = test::read(proj / ".codex" / "config.toml");
  CHECK(core::contains(ct, "[mcp_servers.karkas]"));
  CHECK(core::contains(ct, "/usr/local/bin/karkas"));
  CHECK(core::contains(ct, R"("--client", "codex")"));

  // Antigravity writes ~/.gemini/config/mcp_config.json.
  auto ra = llm::connect_mcp_client(proj, "agy", env);
  REQUIRE(ra);
  CHECK(ra->config_file == home / ".gemini" / "config" / "mcp_config.json");
  auto ja = json::parse(test::read(ra->config_file));
  CHECK(ja["mcpServers"]["karkas"]["command"] == "/usr/local/bin/karkas");
}

TEST_CASE("discover: connecting Claude Code puts the digest into each new chat, its settings stay the user's (ADR 0087)") {
  test::TempDir tmp{"claude_hook"};
  auto proj = tmp.path() / "proj";
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  llm::DiscoverOptions env;
  env.home = tmp.path() / "home";
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/opt/my tools/karkas" : ""; };
  const auto file = proj / ".claude" / "settings.json";
  const std::string command = "\"/opt/my tools/karkas\" now --hook";

  // No settings yet: the file holds the hook alone, and goes with it.
  auto r = llm::connect_mcp_client(proj, "claude", env);
  REQUIRE(r);
  auto j = json::parse(test::read(file));
  REQUIRE(j["hooks"]["SessionStart"].size() == 1);
  // The size of the chat after each answer, and a whole big file before it is read (ADR 0088).
  CHECK(j["hooks"]["Stop"][0]["hooks"][0]["command"] == "\"/opt/my tools/karkas\" chat --stop-hook");
  CHECK(j["hooks"]["PreToolUse"][0]["matcher"] == "Read");
  CHECK(j["hooks"]["PreToolUse"][0]["hooks"][0]["command"] == "\"/opt/my tools/karkas\" chat --read-hook");
  auto entry = j["hooks"]["SessionStart"][0];
  CHECK(entry["matcher"] == "startup|clear|compact");  // not resume: that chat has it already
  CHECK(entry["hooks"][0]["type"] == "command");
  CHECK(entry["hooks"][0]["command"] == command);
  CHECK(core::contains(r->summary, ".claude/settings.json"));
  REQUIRE(llm::disconnect_mcp_client(proj, "claude", env));
  CHECK_FALSE(std::filesystem::exists(file));

  // The user's own settings: kept, also their order and their hooks; connected twice, one hook of Karkas.
  const std::string mine =
      R"j({"permissions":{"allow":["Bash(ls)"]},"hooks":{"SessionStart":[{"hooks":[{"type":"command","command":"echo mine"}]}],"Stop":[{"hooks":[{"type":"command","command":"echo stop"}]}]},"env":{"A":"1"}})j";
  test::write(file, mine);
  REQUIRE(llm::connect_mcp_client(proj, "claude", env));
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/bin/karkas" : ""; };
  REQUIRE(llm::connect_mcp_client(proj, "claude", env));
  j = json::parse(test::read(file));
  CHECK(j["permissions"]["allow"][0] == "Bash(ls)");
  REQUIRE(j["hooks"]["SessionStart"].size() == 2);
  CHECK(j["hooks"]["SessionStart"][0]["hooks"][0]["command"] == "echo mine");
  CHECK(j["hooks"]["SessionStart"][1]["hooks"][0]["command"] == "\"/usr/bin/karkas\" now --hook");
  auto text = test::read(file);
  CHECK(text.find("permissions") < text.find("\"hooks\""));
  CHECK(text.find("\"hooks\"") < text.find("\"env\""));
  REQUIRE(llm::disconnect_mcp_client(proj, "claude", env));
  CHECK(nlohmann::ordered_json::parse(test::read(file)) == nlohmann::ordered_json::parse(mine));

  // The model of the project's chats (ADR 0088): set, replaced, taken out; the rest stays.
  REQUIRE(llm::set_claude_chat_model(proj, "sonnet"));
  CHECK(json::parse(test::read(file))["model"] == "sonnet");
  CHECK(json::parse(test::read(file))["env"]["A"] == "1");
  REQUIRE(llm::set_claude_chat_model(proj, ""));
  CHECK_FALSE(json::parse(test::read(file)).contains("model"));

  // Settings Karkas cannot read are not touched: the connection stands, the hook is named.
  test::write(file, "{ // mine\n}");
  auto kept = llm::connect_mcp_client(proj, "claude", env);
  REQUIRE(kept);
  CHECK(test::read(file) == "{ // mine\n}");
  CHECK(core::contains(kept->next_step, "now --hook"));
  // Another client gets no file of Claude Code.
  std::filesystem::remove_all(proj / ".claude");
  REQUIRE(llm::connect_mcp_client(proj, "cursor", env));
  CHECK_FALSE(std::filesystem::exists(file));
}

TEST_CASE("discover: check_ai_health reports NoModels, MissingKey, LocalUnreachable and Ready") {
  FakeGetTransport http;
  llm::DiscoverOptions opts;
  opts.http = &http;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };

  core::Config empty;
  CHECK(llm::check_ai_health(empty, opts).state == llm::AiHealth::State::NoModels);

  core::Config cloud;
  for (const char* t : {"strong", "medium", "cheap"}) {
    cloud.models[t] = {"openai_compat", "deepseek-chat", "https://api.deepseek.com/v1", "", "auto", "DEEPSEEK_API_KEY"};
  }
  auto h_miss = llm::check_ai_health(cloud, opts);
  CHECK(h_miss.state == llm::AiHealth::State::MissingKey);
  CHECK(h_miss.missing_env == "DEEPSEEK_API_KEY");
  CHECK(h_miss.issues.size() == 1);  // one line per variable, not per tier

  opts.get_env = [](std::string_view k) -> std::optional<std::string> {
    return k == "DEEPSEEK_API_KEY" ? std::optional<std::string>("sk-ok") : std::nullopt;
  };
  auto ready = llm::check_ai_health(cloud, opts);
  CHECK(ready.state == llm::AiHealth::State::Ready);
  CHECK(ready.summary == "API");

  core::Config local;
  for (const char* t : {"strong", "medium", "cheap"}) {
    local.models[t] = {"openai_compat", "qwen3-coder", "http://127.0.0.1:11434/v1", "", "auto", ""};
  }
  CHECK(llm::check_ai_health(local, opts).state == llm::AiHealth::State::LocalUnreachable);

  http.responses["http://127.0.0.1:11434/api/tags"] = {200, {}, R"({"models":[{"name":"qwen3-coder"}]})"};
  CHECK(llm::check_ai_health(local, opts).state == llm::AiHealth::State::Ready);

  // Per-tier MCP entry (provider = "mcp") is selectable alongside API tiers and requires no API key.
  core::Config mixed = cloud;
  mixed.models["mcp_agy"] = {"mcp", "Antigravity", "", "", "auto", "", "agy"};
  mixed.levels[0] = "mcp_agy";
  CHECK(mixed.has_mcp_tier());
  CHECK(mixed.tier("mcp_agy")->key_env().empty());
  auto h_mixed = llm::check_ai_health(mixed, opts);
  CHECK(h_mixed.state == llm::AiHealth::State::Ready);
  CHECK(h_mixed.summary == "API + MCP");
}

TEST_CASE("discover: check_ai_health names the tiers the agents use but karkas.toml lacks (ADR 0056)") {
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };

  // Only a named tier was added ("+ Add"): the roles and the workers' routing still use strong / medium / cheap.
  core::Config cfg;
  cfg.models["deepseek"] = {"openai_compat", "deepseek-chat", "https://api.deepseek.com/v1", "", "auto", "DEEPSEEK_API_KEY"};
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::UndefinedTier);
  CHECK(h.summary == "no [models.cheap]");
  CHECK(core::contains(h.detail, "worker routing"));
  CHECK(h.issues.size() == 3);

  // Every role and the workers pinned to it: nothing else is needed.
  for (auto& [role, tier] : cfg.roles) tier = "deepseek";
  for (const char* role : {"integration_tester", "composer", "ask"}) cfg.roles[role] = "deepseek";
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  cfg.levels[1] = "missing";
  auto h2 = llm::check_ai_health(cfg, opts);
  CHECK(h2.state == llm::AiHealth::State::UndefinedTier);
  CHECK(core::contains(h2.detail, "level 1"));

  // Mode mcp with any client: tiers are hints, an undefined one is no problem.
  core::Config mcp;
  mcp.agents_mode = "mcp";
  CHECK(llm::check_ai_health(mcp, opts).state == llm::AiHealth::State::Ready);
}

TEST_CASE("discover: an MCP tier whose client has no karkas entry for the project is reported (ADR 0056)") {
  test::TempDir tmp{"health_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");

  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };

  core::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"anthropic", "claude-sonnet-5-5"};
  cfg.models["mcp_agy"] = {"mcp", "", "", "", "auto", "", "agy"};
  cfg.levels[1] = "mcp_agy";
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::McpNoClient);
  CHECK(h.unconnected_client == "agy");
  CHECK(h.summary == "Antigravity not connected");

  REQUIRE(llm::connect_mcp_client(proj, "agy", opts, false));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);

  // Antigravity's config is global: once it serves another project, this one is not connected any more.
  auto other = tmp.path() / "other";
  std::filesystem::create_directories(other);
  auto r = llm::connect_mcp_client(other, "agy", opts, false);
  REQUIRE(r);
  CHECK(core::contains(r->summary, "replaced the entry of " + core::normalize(proj).string()));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::McpNoClient);

  // Mode mcp without a launcher: some client must have karkas registered for the project.
  core::Config mcp;
  mcp.agents_mode = "mcp";
  auto h_none = llm::check_ai_health(mcp, opts);
  CHECK(h_none.state == llm::AiHealth::State::McpNoClient);
  REQUIRE(llm::connect_mcp_client(proj, "cursor", opts, false));
  CHECK(llm::check_ai_health(mcp, opts).state == llm::AiHealth::State::Ready);
}

TEST_CASE("discover: which clients start by themselves - the AIs connected to the project, or Claude Code (ADR 0075, 0076)") {
  test::TempDir tmp{"launch"};
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  bool claude_installed = true;
  bool agy_installed = false;
  bool served = false;
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.find_exe = [&](const std::string& n) {
    if (n == "karkas" || (claude_installed && n == "claude") || (agy_installed && n == "agy")) return "/usr/local/bin/" + n;
    return std::string();
  };
  opts.get_env = [&](std::string_view n) -> std::optional<std::string> {
    return served && n == llm::kServedByClient ? std::optional<std::string>("1") : std::nullopt;
  };
  core::Config cfg;
  cfg.agents_mode = "mcp";
  cfg.mcp_launch = "auto";
  CHECK(llm::resolve_launch(cfg, opts) == "auto");
  CHECK(llm::launch_clients(cfg, opts) == std::vector<std::string>{"claude"});
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(llm::check_ai_health(cfg, opts).summary == "MCP (launch: Claude Code)");
  served = true;  // started by a client's kk_task: that client serves the turns
  CHECK(llm::resolve_launch(cfg, opts).empty());
  served = false;
  claude_installed = false;
  CHECK(llm::resolve_launch(cfg, opts).empty());
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::McpNoClient);

  // Antigravity connected to the project and installed: it starts by itself without Claude Code.
  agy_installed = true;
  REQUIRE(llm::connect_mcp_client(proj, "agy", opts, true));
  auto reloaded = core::load_config(proj);
  REQUIRE(reloaded);
  cfg = *reloaded;
  CHECK(llm::resolve_launch(cfg, opts) == "auto");
  CHECK(llm::launch_clients(cfg, opts) == std::vector<std::string>{"agy"});
  CHECK(llm::launch_client_for("agy", llm::launch_clients(cfg, opts)) == "agy");
  CHECK(llm::launch_client_for("", llm::launch_clients(cfg, opts)) == "agy");
  CHECK(llm::launch_client_for("cursor", llm::launch_clients(cfg, opts)).empty());
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(llm::check_ai_health(cfg, opts).summary == "MCP (launch: Antigravity)");

  // Cursor only (an IDE without a headless CLI): the turns wait for Cursor even when Claude Code is installed.
  std::filesystem::remove_all(opts.home.value());
  test::write(proj / "karkas.toml", "[agents]\nmode = \"mcp\"\n");
  claude_installed = true;
  agy_installed = false;
  REQUIRE(llm::connect_mcp_client(proj, "cursor", opts, false));
  cfg = *core::load_config(proj);
  CHECK(llm::resolve_launch(cfg, opts).empty());
  cfg.mcp_client = "claude";
  CHECK(llm::resolve_launch(cfg, opts) == "auto");
  CHECK(llm::launch_clients(cfg, opts) == std::vector<std::string>{"claude"});
  // What the config names is taken as it is.
  cfg.mcp_launch = "codex";
  CHECK(llm::resolve_launch(cfg, opts) == "codex");
  cfg.mcp_launch.clear();
  CHECK(llm::resolve_launch(cfg, opts).empty());
}

TEST_CASE("discover: a key pasted as api_key_env is reported and stops its tier, without being repeated (ADR 0057)") {
  core::Config cfg;
  auto r = core::apply_config_text(cfg,
                                   "[models.strong]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\n"
                                   "base_url = \"https://api.deepseek.com/v1\"\napi_key_env = \"sk-live0123456789abcdef\"\n",
                                   "karkas.toml");
  REQUIRE(r);
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::string("set"); };
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::BadKeyVariable);
  CHECK(h.key_in_file);
  CHECK(h.bad_key_tier == "strong");
  CHECK(h.summary == "API key in karkas.toml");
  for (const auto& i : h.issues) CHECK_FALSE(core::contains(i, "live0123"));

  FakeGetTransport http;
  auto p = llm::make_provider(*cfg.tier("strong"), cfg, http);
  REQUIRE_FALSE(p);
  CHECK(core::contains(p.error().message, "API key itself"));
  CHECK_FALSE(core::contains(p.error().message, "live0123"));
}

TEST_CASE("discover: MCP client ids from clientInfo, display names and the model of an MCP tier (ADR 0056)") {
  CHECK(llm::mcp_client_from_info("claude-code") == "claude");
  CHECK(llm::mcp_client_from_info("cursor-vscode") == "cursor");
  CHECK(llm::mcp_client_from_info("Visual Studio Code") == "vscode");
  CHECK(llm::mcp_client_from_info("codex-mcp-client") == "codex");
  CHECK(llm::mcp_client_from_info("gemini-cli-mcp-client") == "gemini");
  CHECK(llm::mcp_client_from_info("qwen-code-mcp-client") == "qwen");
  CHECK(llm::mcp_client_from_info("Antigravity") == "agy");
  CHECK(llm::mcp_client_from_info("some-inspector").empty());
  CHECK(llm::mcp_client_name("agy") == "Antigravity");
  CHECK(llm::mcp_client_name("my-client") == "my-client");

  core::ModelTier legacy{"mcp", "Antigravity", "", "", "auto", "", "agy"};
  CHECK(llm::mcp_tier_model(legacy).empty());  // a display name written by ADR 0055, not a model
  CHECK(llm::tier_display_model(legacy) == "Antigravity");
  CHECK(legacy.bound_client() == "agy");
  core::ModelTier with_model{"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};
  CHECK(llm::mcp_tier_model(with_model) == "claude-sonnet-5-5");
  core::ModelTier any{"mcp", "", "", "", "auto", "", "generic"};
  CHECK(any.bound_client().empty());
  CHECK(llm::tier_display_model(any) == "Any MCP client");
  core::ModelTier api{"openai_compat", "deepseek-chat"};
  CHECK(api.bound_client().empty());
  CHECK(llm::mcp_tier_model(api) == "deepseek-chat");
}

TEST_CASE("discover: a registration by the client's own command counts as connected (claude mcp add, codex mcp add)") {
  test::TempDir tmp{"own_cmd"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.find_exe = [](const std::string&) { return std::string(); };
  auto connected = [&](const char* id) {
    for (const auto& c : llm::discover_clients(opts)) {
      if (c.id == id) return c.connected;
    }
    return false;
  };
  CHECK_FALSE(connected("claude"));
  CHECK_FALSE(connected("codex"));
  json claude = {{"projects", {{core::normalize(proj).string(), {{"mcpServers", {{"karkas", {{"command", "karkas"}}}}}}}}}};
  test::write(home / ".claude.json", claude.dump());
  CHECK(connected("claude"));
  test::write(home / ".codex" / "config.toml",
              "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\"--project\", \"/elsewhere\", \"mcp\"]\n");
  CHECK_FALSE(connected("codex"));  // it serves another project
  test::write(home / ".codex" / "config.toml",
              "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\"--project\", \"" + core::normalize(proj).string() + "\", \"mcp\"]\n");
  CHECK(connected("codex"));
}

TEST_CASE("discover: Goose is not written into .mcp.json, and its YAML tells whether it is connected") {
  test::TempDir tmp{"goose"};
  auto proj = tmp.path() / "proj";
  auto cfg_home = tmp.path() / "cfg";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = tmp.path() / "home";
  opts.config_home = cfg_home;
  opts.find_exe = [](const std::string& n) { return n == "goose" ? "/usr/bin/goose" : ""; };

  auto r = llm::connect_mcp_client(proj, "goose", opts, false);
  REQUIRE(r);
  CHECK_FALSE(std::filesystem::exists(proj / ".mcp.json"));
  CHECK(core::contains(r->next_step, "goose configure"));
  CHECK(r->tier_name == "mcp_goose");

  // Claude Code's .mcp.json does not make Goose look connected.
  REQUIRE(llm::connect_mcp_client(proj, "claude", opts, false));
  auto clients = llm::discover_clients(opts);
  auto goose = std::find_if(clients.begin(), clients.end(), [](const llm::DiscoveredClient& c) { return c.id == "goose"; });
  REQUIRE(goose != clients.end());
  CHECK(goose->found);
  CHECK_FALSE(goose->connected);

  test::write(cfg_home / "goose" / "config.yaml",
              "extensions:\n  karkas:\n    cmd: karkas\n    args: [\"--project\", \"" + core::normalize(proj).string() + "\", \"mcp\"]\n");
  clients = llm::discover_clients(opts);
  goose = std::find_if(clients.begin(), clients.end(), [](const llm::DiscoveredClient& c) { return c.id == "goose"; });
  CHECK(goose->connected);
}

TEST_CASE("discover: add_api_tier and connect_mcp_client(switch_mode=false) allow mixing API and MCP per level") {
  test::TempDir tmp{"mix_levels"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n[agents]\nmode = \"api\"\n");

  auto ds = llm::api_from_preset("deepseek");
  REQUIRE(ds);
  REQUIRE(llm::add_api_tier(proj, "deepseek", *ds));

  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? "/usr/local/bin/karkas" : ""; };
  auto mc = llm::connect_mcp_client(proj, "agy", env, false);
  REQUIRE_MESSAGE(mc, (mc ? "" : mc.error().str()));
  CHECK(mc->tier_name == "mcp_agy");

  auto cfg = core::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->agents_mode == "api");  // kept per-tier mode
  REQUIRE(cfg->tier("deepseek") != nullptr);
  CHECK(cfg->tier("deepseek")->provider == "openai_compat");
  REQUIRE(cfg->tier("mcp_agy") != nullptr);
  CHECK(cfg->tier("mcp_agy")->is_mcp());
  CHECK(cfg->tier("mcp_agy")->mcp_client == "agy");
  CHECK(cfg->tier("mcp_agy")->model.empty());  // the client runs its own model; no display name as a model (ADR 0056)
}

// --- Karkas Hub client (docs/adr/0062) --------------------------------------------------------


#include "kk/llm/hub.hpp"

namespace {

// A Hub in memory: each path answers from a queue (the last answer repeats); requests are recorded.
struct FakeHub final : llm::IHttpTransport {
  std::map<std::string, std::vector<llm::HttpResponse>> answers;
  std::vector<llm::HttpRequest> seen;
  kk::Result<llm::HttpResponse> reply(const llm::HttpRequest& req) {
    seen.push_back(req);
    auto path = req.url.substr(req.url.find("/v1/"));
    auto it = answers.find(path);
    if (it == answers.end() || it->second.empty()) return llm::HttpResponse{404, {}, R"({"message":"no such path"})"};
    auto r = it->second.front();
    if (it->second.size() > 1) it->second.erase(it->second.begin());
    return r;
  }
  kk::Result<llm::HttpResponse> post(const llm::HttpRequest& req) override { return reply(req); }
  kk::Result<llm::HttpResponse> get(const llm::HttpRequest& req) override { return reply(req); }
  [[nodiscard]] std::string header(std::size_t i, const std::string& name) const {
    for (const auto& [k, v] : seen[i].headers) {
      if (k == name) return v;
    }
    return {};
  }
};

}  // namespace

TEST_CASE("hub: login by device code, pending first, then the token saved for the owner only") {
  FakeHub hub;
  hub.answers["/v1/auth/device"] = {{200, {}, R"({"device_code":"dc1","user_code":"ABCD-1234","verify_url":"https://hub.test/d","interval_s":1,"expires_s":60})"}};
  hub.answers["/v1/auth/token"] = {{400, {}, R"({"error":"authorization_pending"})"},
                                   {200, {}, R"({"access_token":"tok","refresh_token":"ref","expires_s":3600,"user":"ann"})"}};
  auto d = llm::start_device_login(hub, "https://hub.test/", "laptop");
  REQUIRE_MESSAGE(d, (d ? "" : d.error().str()));
  CHECK(d->user_code == "ABCD-1234");
  CHECK(hub.seen[0].url == "https://hub.test/v1/auth/device");
  CHECK(hub.header(0, "x-karkas-protocol") == "1");
  auto first = llm::poll_device_login(hub, "https://hub.test", d->device_code);
  REQUIRE(first);
  CHECK_FALSE(first->has_value());
  auto second = llm::poll_device_login(hub, "https://hub.test", d->device_code);
  REQUIRE(second);
  REQUIRE(second->has_value());
  CHECK((*second)->access_token == "tok");
  CHECK((*second)->user == "ann");

  test::TempDir tmp{"creds"};
  auto path = tmp.path() / "karkas" / "credentials.json";
  REQUIRE(llm::save_credentials(**second, path));
#ifndef _WIN32  // owner only; Windows keeps the rights of the user's own folder
  CHECK((std::filesystem::status(path).permissions() & std::filesystem::perms::all) ==
        (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif
  auto back = llm::load_credentials(path);
  REQUIRE(back);
  CHECK(back->access_token == "tok");
  CHECK(llm::hub_token(path) == "tok");
  REQUIRE(llm::delete_credentials(path));
  CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("hub: a schema role's turn goes to the Hub with its role and comes back as tool calls") {
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {{200, {}, R"({"content":[{"type":"text","text":"routing"},{"type":"tool_use","id":"tu_1","name":"dispatch","input":{"block":"dsp"}}],
                                             "stop_reason":"tool_use","usage":{"input":900,"output":40,"cache_read":700}})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "tok";
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.model = "schema";
  req.system = {llm::ContentBlock::make_text("You are the ORCHESTRATOR.")};
  req.tools = {{"dispatch", "send the ticket down", R"({"type":"object"})", false}};
  req.messages = {{"user", {llm::ContentBlock::make_text("a bug")}}};
  req.meta_json = R"({"journal":"r1.jsonl","ticket":"T-0001","role":"orchestrator","block":"root"})";
  auto r = p.send(req);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(r->tool_uses().size() == 1);
  CHECK(r->tool_uses()[0]->name == "dispatch");
  CHECK(r->usage.cache_read_tokens == 700);
  REQUIRE(hub.seen.size() == 1);
  CHECK(hub.header(0, "authorization") == "Bearer tok");
  auto body = json::parse(hub.seen[0].body);
  CHECK(body["role"] == "orchestrator");
  CHECK(body["ticket"] == "T-0001");
  CHECK(body["system"] == "You are the ORCHESTRATOR.");
  CHECK(body["tools"][0]["name"] == "dispatch");
}

TEST_CASE("hub: errors say what to do, and fair use waits are retried") {
  CHECK(core::contains(llm::HubProvider::error_text(401, "{}"), "karkas login"));
  CHECK(core::contains(llm::HubProvider::error_text(402, "{}"), "subscription"));
  CHECK(core::contains(llm::HubProvider::error_text(403, R"({"message":"role not allowed"})"), "role not allowed"));
  CHECK(core::contains(llm::HubProvider::error_text(409, "{}"), "update Karkas"));
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {{429, {{"retry-after", "1"}}, R"({"error":"fair_use"})"}, {200, {}, R"({"content":[{"type":"text","text":"ok"}]})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "tok";
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.messages = {{"user", {llm::ContentBlock::make_text("x")}}};
  auto r = p.send(req);
  REQUIRE(r);
  CHECK(r->text() == "ok");
  CHECK(hub.seen.size() == 2);
  llm::HubOptions none = o;
  none.token.clear();
  CHECK_FALSE(llm::HubProvider(hub, none).send(req));
}

TEST_CASE("hub: a tier on Karkas AI without a login is a health problem, never a missing key") {
  test::TempDir tmp{"hub_health"};
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.config_home = tmp.path();
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  core::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"karkas_ai", "schema"};
  auto unavailable = llm::check_ai_health(cfg, opts);
  CHECK(unavailable.state == llm::AiHealth::State::HubLogin);
  REQUIRE_FALSE(unavailable.issues.empty());
  CHECK(core::contains(unavailable.issues[0], "not available yet"));
  cfg.hub_url = "https://hub.test";
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::HubLogin);
  CHECK(h.summary == "Karkas AI: not logged in");
  REQUIRE(llm::save_credentials({"https://hub.test", "tok", "", 0, "ann"}, tmp.path() / "karkas" / "credentials.json"));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(core::ModelTier{"karkas_ai", "schema"}.key_env().empty());
}

TEST_CASE("hub: thinking blocks go to the Hub and back unchanged, a late error after keep-alive spaces is retried") {
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {
      {200, {}, R"(     {"error":"model_busy","message":"busy","status":503,"retry_after":1})"},
      {200, {}, R"(   {"content":[{"type":"thinking","thinking":"","signature":"sig-2"},{"type":"tool_use","id":"tu_2","name":"dispatch","input":{}}],"stop_reason":"tool_use"})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "tok";
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.tools = {{"dispatch", "send the ticket down", R"({"type":"object"})", false}};
  llm::ContentBlock thinking;
  thinking.type = llm::ContentBlock::Type::Other;
  thinking.raw_json = R"({"type":"thinking","thinking":"","signature":"sig-1"})";
  llm::ContentBlock call;
  call.type = llm::ContentBlock::Type::ToolUse;
  call.id = "tu_1";
  call.name = "dispatch";
  req.messages = {{"user", {llm::ContentBlock::make_text("a bug")}},
                  {"assistant", {thinking, call}},
                  {"user", {llm::ContentBlock::make_tool_result("tu_1", "no such block", true)}}};
  auto r = p.send(req);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(hub.seen.size() == 2);
  auto body = json::parse(hub.seen[1].body);
  CHECK(body["messages"][1]["content"][0]["signature"] == "sig-1");
  CHECK(body["messages"][1]["content"][1]["name"] == "dispatch");
  REQUIRE(r->content.size() == 2);
  CHECK(r->content[0].type == llm::ContentBlock::Type::Other);
  CHECK(core::contains(r->content[0].raw_json, "sig-2"));
  CHECK(r->tool_uses().size() == 1);
}

TEST_CASE("hub: an ended access token is refreshed once with the saved refresh token") {
  test::TempDir tmp{"hub_refresh"};
  auto creds = tmp.path() / "karkas" / "credentials.json";
  REQUIRE(llm::save_credentials({"https://hub.test", "old", "ref-1", 0, "ann"}, creds));
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {{401, {}, R"({"error":"unauthorized"})"}, {200, {}, R"({"content":[{"type":"text","text":"ok"}]})"}};
  hub.answers["/v1/auth/refresh"] = {{200, {}, R"({"access_token":"new","refresh_token":"ref-2","expires_s":3600,"user":"ann"})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "old";
  o.credentials = creds;
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.messages = {{"user", {llm::ContentBlock::make_text("x")}}};
  auto r = p.send(req);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->text() == "ok");
  REQUIRE(hub.seen.size() == 3);
  CHECK(hub.header(2, "authorization") == "Bearer new");
  auto saved = llm::load_credentials(creds);
  REQUIRE(saved);
  CHECK(saved->refresh_token == "ref-2");
  // Without a Hub address Karkas AI is "not available yet", whatever the login.
  llm::HubOptions none;
  none.token = "tok";
  auto n = llm::HubProvider(hub, none).send(req);
  REQUIRE_FALSE(n);
  CHECK(core::contains(n.error().message, "not available yet"));
}

TEST_CASE("hub: team project calls carry the method and the login, errors carry the Hub's words (ADR 0066)") {
  FakeHub hub;
  hub.answers["/v1/projects/game-x/assignments/dsp"] = {{422, {}, R"({"error":"not_assignable","message":"dsp holds the shared block x"})"}};
  hub.answers["/v1/projects"] = {{201, {}, R"({"name":"game-x","git":"https://hub.test/git/game-x.git"})"}};
  auto made = llm::hub_api(hub, "https://hub.test", "POST", "/v1/projects", R"({"name":"game-x"})", "tok");
  REQUIRE(made);
  CHECK(core::contains(*made, "game-x.git"));
  CHECK(hub.seen[0].method.empty());  // POST
  auto refused = llm::hub_api(hub, "https://hub.test", "PUT", "/v1/projects/game-x/assignments/dsp", R"({"member":"alice"})", "tok");
  REQUIRE_FALSE(refused);
  CHECK(core::contains(refused.error().message, "holds the shared block"));
  CHECK(hub.seen[1].method == "PUT");
  CHECK(hub.header(1, "authorization") == "Bearer tok");
  CHECK_FALSE(llm::hub_api(hub, "", "GET", "/v1/projects", "", "tok"));     // no Hub: not available yet
  CHECK_FALSE(llm::hub_api(hub, "https://hub.test", "GET", "/v1/projects", "", ""));  // not logged in
}

TEST_CASE("hub: git's credential helper answers only for the Hub's host") {
  const std::string req = "protocol=https\nhost=hub.test:8443\npath=git/game-x.git\n\n";
  CHECK(llm::git_credential_answer(req, "https://hub.test:8443", "kha_1") == "username=karkas\npassword=kha_1\n");
  CHECK(llm::git_credential_answer("protocol=https\nhost=github.com\n\n", "https://hub.test:8443", "kha_1").empty());
  CHECK(llm::git_credential_answer(req, "https://hub.test:8443", "").empty());
}

TEST_CASE("discover: disconnect_mcp_client undoes connect_mcp_client - the client's entry, its tier and the pins that named it") {
  test::TempDir tmp{"disconnect_mcp"};
  auto home = tmp.path() / "home";
  auto proj = tmp.path() / "proj";
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  // A server of the user's own in opencode.json stays.
  test::write(proj / "opencode.json", R"({"$schema":"https://opencode.ai/config.json","mcp":{"other":{"type":"local","command":["foo"]}}})");
  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" || n == "opencode" ? "/usr/local/bin/" + n : std::string(); };
  REQUIRE(llm::connect_mcp_client(proj, "opencode", env));
  for (auto [sec, key] : {std::pair{"mcp.roles", "architect"}, {"mcp.levels", "2"}, {"mcp.blocks", "game.flow"}, {"roles", "tester"}}) {
    REQUIRE(core::write_config_value(proj, sec, key, std::string("mcp_opencode")));
  }
  REQUIRE(core::write_config_value(proj, "mcp.roles", "worker", std::string("cheap")));
  REQUIRE(core::write_config_value(proj, "agents", "launch", std::string("opencode")));
  // Cursor's file held karkas only: it goes, and so does the folder connect made for it.
  REQUIRE(llm::connect_mcp_client(proj, "cursor", env, false));

  auto r = llm::disconnect_mcp_client(proj, "opencode", env);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->tier_name == "mcp_opencode");
  auto j = json::parse(test::read(proj / "opencode.json"));
  CHECK(j["mcp"].contains("other"));
  CHECK_FALSE(j["mcp"].contains("karkas"));
  auto cfg = core::load_config(proj);
  REQUIRE(cfg);
  CHECK(cfg->tier("mcp_opencode") == nullptr);
  CHECK(cfg->mcp_maps.roles.at("architect") != "mcp_opencode");
  CHECK(cfg->api_maps.roles.at("tester") != "mcp_opencode");
  CHECK_FALSE(cfg->mcp_maps.levels.contains(2));
  CHECK_FALSE(cfg->mcp_maps.block_tiers.contains("game.flow"));
  CHECK(cfg->mcp_maps.roles.at("worker") == "cheap");
  CHECK(cfg->mcp_launch == "auto");
  CHECK(r->unpinned.size() == 4);
  CHECK(cfg->tier("mcp_cursor") != nullptr);  // only the client named goes
  llm::DiscoverOptions o = env;
  o.project_root = proj;
  for (const auto& c : llm::discover_clients(o)) {
    if (c.id == "opencode") CHECK_FALSE(c.connected);
  }
  CHECK(r->next_step.empty());

  REQUIRE(llm::disconnect_mcp_client(proj, "cursor", env));
  CHECK_FALSE(std::filesystem::exists(proj / ".cursor"));
  CHECK_FALSE(core::load_config(proj)->tier("mcp_cursor"));

  // Codex keeps it in TOML.
  test::write(proj / ".codex" / "config.toml", "model = \"o3\"\n");
  REQUIRE(llm::connect_mcp_client(proj, "codex", env, false));
  REQUIRE(llm::disconnect_mcp_client(proj, "codex", env));
  auto ct = test::read(proj / ".codex" / "config.toml");
  CHECK_FALSE(core::contains(ct, "karkas"));
  CHECK(core::contains(ct, "model = \"o3\""));
}

TEST_CASE("discover: disconnect_api takes out every tier of the AI and the pins that named them, and nothing else") {
  test::TempDir tmp{"disconnect_api"};
  auto proj = tmp.path();
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  auto ds = llm::api_from_preset("deepseek");
  REQUIRE(ds);
  REQUIRE(llm::apply_api_preset(proj, *ds));         // strong, medium, cheap
  REQUIRE(llm::add_api_tier(proj, "deepseek", *ds));  // and one more, by name
  auto oll = llm::api_from_preset("ollama");
  REQUIRE(oll);
  REQUIRE(llm::add_api_tier(proj, "local", *oll));    // another AI stays
  REQUIRE(core::write_config_value(proj, "roles", "architect", std::string("deepseek")));
  REQUIRE(core::write_config_value(proj, "levels", "2", std::string("strong")));
  REQUIRE(core::write_config_value(proj, "mcp.blocks", "game.flow", std::string("cheap")));
  REQUIRE(core::write_config_value(proj, "roles", "tester", std::string("local")));

  auto r = llm::disconnect_api(proj, *ds);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->tiers == std::vector<std::string>{"cheap", "deepseek", "medium", "strong"});
  CHECK(r->unpinned.size() == 3);
  CHECK(core::contains(r->summary, "DeepSeek"));
  auto cfg = core::load_config(proj);
  REQUIRE(cfg);
  for (const char* t : {"strong", "medium", "cheap", "deepseek"}) CHECK_MESSAGE(cfg->tier(t) == nullptr, t);
  CHECK(cfg->tier("local") != nullptr);
  CHECK(cfg->api_maps.roles.at("tester") == "local");
  CHECK(cfg->api_maps.roles.at("architect") != "deepseek");
  CHECK_FALSE(cfg->api_maps.levels.contains(2));
  CHECK_FALSE(cfg->mcp_maps.block_tiers.contains("game.flow"));
  // Nothing of it is left: it says so.
  CHECK_FALSE(llm::disconnect_api(proj, *ds));
}

TEST_CASE("discover: disconnect_mcp_client leaves what serves another project, and names what the client registered itself") {
  test::TempDir tmp{"disconnect_other"};
  auto home = tmp.path() / "home";
  auto a = tmp.path() / "a";
  auto b = tmp.path() / "b";
  std::filesystem::create_directories(a);
  std::filesystem::create_directories(b);
  llm::DiscoverOptions env;
  env.home = home;
  env.find_exe = [](const std::string& n) { return n == "karkas" ? std::string("/usr/local/bin/karkas") : std::string(); };
  // Antigravity's config is global and serves b now: a's disconnect takes a's tier only.
  REQUIRE(llm::connect_mcp_client(a, "agy", env, false));
  REQUIRE(llm::connect_mcp_client(b, "agy", env, false));
  auto r = llm::disconnect_mcp_client(a, "agy", env);
  REQUIRE(r);
  auto ja = json::parse(test::read(home / ".gemini" / "config" / "mcp_config.json"));
  CHECK(ja["mcpServers"]["karkas"]["args"][1] == core::normalize(b).string());
  CHECK(core::load_config(a)->tier("mcp_agy") == nullptr);
  CHECK(core::load_config(b)->tier("mcp_agy") != nullptr);

  // `claude mcp add` wrote ~/.claude.json: Karkas does not edit that file, it says how to remove it.
  test::write(home / ".claude.json", R"({"mcpServers":{"karkas":{"command":"karkas","args":["mcp"]}}})");
  REQUIRE(llm::connect_mcp_client(a, "claude", env, false));
  REQUIRE(core::write_config_value(a, "agents", "client", std::string("claude")));
  auto rc = llm::disconnect_mcp_client(a, "claude", env);
  REQUIRE(rc);
  CHECK_FALSE(std::filesystem::exists(a / ".mcp.json"));
  CHECK(core::load_config(a)->mcp_client == "any");
  CHECK_MESSAGE(core::contains(rc->next_step, "claude mcp remove karkas"), rc->next_step);
  CHECK_FALSE(llm::disconnect_mcp_client(a, "nope", env));
}

TEST_CASE("discover: an entry that cannot start Karkas is told apart from a connection, and Karkas repairs its own (ADR 0084)") {
  test::TempDir tmp{"dead_entry"};
  const auto home = tmp.path() / "home";
  const auto proj = core::normalize(tmp.path() / "proj");
  std::filesystem::create_directories(proj);
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  std::string karkas = "/usr/local/bin/karkas";
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "cfg";
  opts.probe_local = false;
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  opts.find_exe = [&](const std::string& n) { return n == "karkas" ? karkas : n == "agy" || n == "opencode" ? "/usr/local/bin/" + n : std::string(); };
  REQUIRE(llm::connect_mcp_client(proj, "agy", opts, true));
  REQUIRE(llm::connect_mcp_client(proj, "opencode", opts, true));
  const auto agy_file = home / ".gemini" / "config" / "mcp_config.json";
  const auto oc_file = proj / "opencode.json";
  auto client = [&](const std::string& id) {
    for (const auto& c : llm::discover_clients(opts)) {
      if (c.id == id) return c;
    }
    return llm::DiscoveredClient{};
  };
  const auto cfg = *core::load_config(proj);
  CHECK(client("agy").dead_command.empty());
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(llm::repair_mcp_entries(proj, opts).empty());  // nothing to do

  // What karkas-gui wrote on Windows: the bare name, where PATH has no karkas. Antigravity then ran without the tools.
  auto set_command = [](const std::filesystem::path& f, const char* key, const std::string& command) {
    auto text = json::parse(test::read(f));
    auto& c = text[key]["karkas"]["command"];
    (c.is_array() ? c[0] : c) = command;
    test::write(f, text.dump(2));
  };
  karkas.clear();
  set_command(agy_file, "mcpServers", "karkas");
  CHECK(client("agy").connected);
  CHECK(client("agy").dead_command == "karkas");
  CHECK(client("agy").entry_path == agy_file);
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::McpNoClient);
  const auto issues = core::join(h.issues, "\n");
  CHECK_MESSAGE(core::contains(issues, "Antigravity cannot start Karkas"), issues);
  CHECK(core::contains(issues, "karkas ai connect agy"));

  // A Karkas that was moved or deleted: the entries of this project get the path of the one that runs.
  karkas = "/opt/new/karkas";
  const std::string gone = (tmp.path() / "karkas-0.2" / "karkas").string();
  set_command(agy_file, "mcpServers", gone);
  set_command(oc_file, "mcp", gone);
  auto j = json::parse(test::read(agy_file));
  j["mcpServers"]["other"] = {{"command", "foo"}};
  j["theme"] = "dark";
  test::write(agy_file, j.dump(2));
  auto fixed = llm::repair_mcp_entries(proj, opts);
  REQUIRE(fixed.size() == 2);
  for (const auto& r : fixed) {
    CHECK_MESSAGE(r.error.empty(), r.error);
    CHECK(r.was == gone);
    CHECK(r.now == karkas);
  }
  j = json::parse(test::read(agy_file));
  CHECK(j["mcpServers"]["karkas"]["command"] == karkas);
  CHECK(j["mcpServers"]["karkas"]["args"] == json::array({"--project", proj.string(), "mcp", "--client", "agy"}));
  CHECK(j["mcpServers"]["other"]["command"] == "foo");
  CHECK(j["theme"] == "dark");
  auto oc = json::parse(test::read(oc_file));
  CHECK(oc["mcp"]["karkas"]["command"][0] == karkas);
  CHECK(oc["mcp"]["karkas"]["command"][1] == "--project");
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);

  // Codex keeps it in TOML.
  REQUIRE(llm::connect_mcp_client(proj, "codex", opts, false));
  const auto codex_file = proj / ".codex" / "config.toml";
  test::write(codex_file, "[mcp_servers.karkas]\ncommand = " + json(gone).dump() + "\nargs = []\n");
  CHECK(client("codex").dead_command == gone);
  REQUIRE(llm::repair_mcp_entries(proj, opts).size() == 1);
  CHECK(client("codex").dead_command.empty());

  // Claude Code's hook starts the same program (ADR 0087); one the user took out stays out.
  REQUIRE(llm::connect_mcp_client(proj, "claude", opts, false));
  const auto hook_file = proj / ".claude" / "settings.json";
  const auto gone_hook = std::filesystem::path(gone).generic_string();  // as the hook names a program, on Windows too
  test::write(hook_file, core::replace_all(test::read(hook_file), karkas, gone_hook));
  set_command(proj / ".mcp.json", "mcpServers", gone);
  CHECK_FALSE(llm::repair_mcp_entries(proj, opts).empty());
  CHECK(core::contains(test::read(hook_file), karkas));
  CHECK_FALSE(core::contains(test::read(hook_file), gone_hook));
  std::filesystem::remove(hook_file);
  set_command(proj / ".mcp.json", "mcpServers", gone);
  CHECK_FALSE(llm::repair_mcp_entries(proj, opts).empty());
  CHECK_FALSE(std::filesystem::exists(hook_file));

  // Another project's entry and one the user wrote without a project are not Karkas's to change.
  test::write(agy_file, json{{"mcpServers", {{"karkas", {{"command", gone}, {"args", {"--project", "/elsewhere", "mcp"}}}}}}}.dump());
  CHECK(llm::repair_mcp_entries(proj, opts).empty());
  test::write(agy_file, json{{"mcpServers", {{"karkas", {{"command", gone}, {"args", {"mcp"}}}}}}}.dump());
  CHECK(client("agy").dead_command == gone);
  CHECK(llm::repair_mcp_entries(proj, opts).empty());
  CHECK(core::contains(test::read(agy_file), json(gone).dump()));
}

TEST_CASE("discover: OpenCode's own config in ~/.config, with comments and its servers one level down (ADR 0084)") {
  test::TempDir tmp{"opencode_cfg"};
  const auto home = tmp.path() / "home";
  const auto proj = core::normalize(tmp.path() / "proj");
  std::filesystem::create_directories(proj);
  llm::DiscoverOptions opts;
  opts.project_root = proj;
  opts.home = home;
  opts.config_home = tmp.path() / "AppData";  // Windows: %APPDATA%, where OpenCode does not look
  opts.probe_local = false;
  opts.find_exe = [](const std::string& n) { return n == "karkas" ? std::string("/usr/local/bin/karkas") : std::string(); };
  auto opencode = [&] {
    for (const auto& c : llm::discover_clients(opts)) {
      if (c.id == "opencode") return c;
    }
    return llm::DiscoveredClient{};
  };
  CHECK_FALSE(opencode().found);
  const auto file = home / ".config" / "opencode" / "opencode.jsonc";
  auto entry = [&](const std::string& project) {
    return "{\n  // mine\n  \"mcp\": {\"servers\": {\"karkas\": {\"type\": \"local\", \"command\": [\"/usr/local/bin/karkas\", \"-C\", " +
           json(project).dump() + ", \"mcp\"]}}}\n}\n";
  };
  test::write(file, entry(proj.string()));
  CHECK(opencode().found);
  CHECK(opencode().connected);
  CHECK(opencode().entry_path == file);
  test::write(file, entry("/elsewhere"));
  CHECK_FALSE(opencode().connected);
  // In a project: an entry one level down is replaced where it stands and taken out again.
  test::write(proj / "karkas.toml", "[project]\nlang = \"cpp\"\n");
  test::write(proj / "opencode.json", R"({"mcp":{"servers":{"karkas":{"type":"local","command":["old"]}}}})");
  REQUIRE(llm::connect_mcp_client(proj, "opencode", opts, false));
  auto j = json::parse(test::read(proj / "opencode.json"));
  CHECK(j["mcp"]["servers"]["karkas"]["command"][0] == "/usr/local/bin/karkas");
  CHECK_FALSE(j["mcp"].contains("karkas"));
  REQUIRE(llm::disconnect_mcp_client(proj, "opencode", opts));
  CHECK_FALSE(opencode().connected);
}
