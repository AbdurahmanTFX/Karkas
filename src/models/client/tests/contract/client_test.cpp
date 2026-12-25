#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/models/http.hpp"
#include "kk/models/provider.hpp"
#include "kk/models/turn_json.hpp"
#include "kk/models/types.hpp"
#include "kk/test/http.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

namespace {

std::filesystem::path cassette(const char* name) { return test::fixture("llm") / name; }

models::Request simple_request() {
  models::Request r;
  r.model = "claude-haiku-5-5";
  r.max_tokens = 1000;
  r.system = {models::ContentBlock::make_text("You are the WORKER.", true)};
  r.messages = {{"user", {models::ContentBlock::make_text("hi")}}};
  return r;
}

}  // namespace

TEST_CASE("llm: plain text response and usage (replay)") {
  Sleeps s;
  models::ReplayTransport t(cassette("text.jsonl"));
  models::AnthropicProvider p(t, opts(s));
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
  models::ReplayTransport t(cassette("tool_use.jsonl"));
  models::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE(r);
  CHECK(r->stop_reason == "tool_use");
  REQUIRE(r->tool_uses().size() == 1);
  const auto* tu = r->tool_uses()[0];
  CHECK(tu->id == "toolu_01");
  CHECK(tu->name == "read_file");
  CHECK(json::parse(tu->input_json)["path"] == "impl/ring.cpp");
  CHECK(r->content[0].type == models::ContentBlock::Type::Other);  // thinking block
  CHECK(r->usage.cache_read_tokens == 1900);

  // The assistant turn goes back unchanged, with the tool result in the next user turn.
  models::Request next = simple_request();
  next.messages.push_back({"assistant", r->content});
  next.messages.push_back({"user", {models::ContentBlock::make_tool_result("toolu_01", "int x;", false)}});
  auto body = json::parse(models::AnthropicProvider::request_json(next));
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
  models::ReplayTransport t(cassette("retry_429.jsonl"));
  models::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE(r);
  CHECK(r->http_attempts == 2);
  CHECK(s.ms == std::vector<long long>{2000});
}

TEST_CASE("llm: 500, 529 and a transport error are retried with exponential backoff") {
  Sleeps s;
  models::ReplayTransport t(cassette("retry_5xx.jsonl"));
  models::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE(r);
  CHECK(r->http_attempts == 4);
  CHECK(s.ms == std::vector<long long>{1000, 2000, 4000});
}

TEST_CASE("llm: 400 is not retried") {
  Sleeps s;
  models::ReplayTransport t(cassette("bad_request.jsonl"));
  models::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "invalid_request_error"));
  CHECK(base::contains(r.error().message, "messages: field required"));
  CHECK(t.remaining() == 1);
  CHECK(s.ms.empty());
}

TEST_CASE("llm: persistent 529 gives up after 5 attempts") {
  Sleeps s;
  models::ReplayTransport t(cassette("overloaded.jsonl"));
  models::AnthropicProvider p(t, opts(s));
  auto r = p.send(simple_request());
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "529"));
  CHECK(s.ms.size() == 4);
  CHECK(t.remaining() == 1);
}

TEST_CASE("llm: request shape - headers, cache markers, no sampling parameters") {
  Sleeps s;
  Capture cap;
  models::AnthropicProvider p(cap, opts(s));
  models::Request r = simple_request();
  r.cache_ttl = "1h";
  r.effort = "medium";
  r.fallbacks = "default";
  r.tools = {{"read_file", "Read a file", R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})", false}};
  for (int i = 0; i < 6; ++i) r.messages.push_back({i % 2 == 0 ? "assistant" : "user", {models::ContentBlock::make_text("m", true)}});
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
  models::AnthropicOptions o;
  models::AnthropicProvider p(cap, o);
  auto r = p.send(simple_request());
  REQUIRE_FALSE(r);
  CHECK(r.error().message == "ANTHROPIC_API_KEY is not set");
  CHECK(cap.seen.empty());
}

TEST_CASE("llm: count_tokens endpoint") {
  Sleeps s;
  models::ReplayTransport t(cassette("count.jsonl"));
  models::AnthropicProvider p(t, opts(s));
  auto n = p.count_tokens(simple_request());
  REQUIRE(n);
  CHECK(*n == 731);
  auto body = json::parse(t.requests().at(0));
  CHECK_FALSE(body.contains("max_tokens"));
}

TEST_CASE("llm: OpenAI-compatible translation") {
  Sleeps s;
  models::ReplayTransport t(cassette("openai.jsonl"));
  models::OpenAIOptions o;
  o.retry = s.policy();
  models::OpenAICompatProvider p(t, o);
  models::Request r = simple_request();
  r.model = "qwen";
  r.tools = {{"report", "Finish", R"({"type":"object","properties":{"status":{"type":"string"}}})", false}};
  models::ContentBlock tu;
  tu.type = models::ContentBlock::Type::ToolUse;
  tu.id = "call_0";
  tu.name = "read_file";
  tu.input_json = R"({"path":"a"})";
  r.messages.push_back({"assistant", {models::ContentBlock::make_text("reading"), tu}});
  r.messages.push_back({"user", {models::ContentBlock::make_tool_result("call_0", "file text", true)}});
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
  models::RecordingTransport rec(cap, d / "c.jsonl");
  Sleeps s;
  models::AnthropicProvider p(rec, opts(s));
  REQUIRE(p.send(simple_request()));
  auto text = test::read(d / "c.jsonl");
  CHECK_FALSE(base::contains(text, "sk-test-secret"));
  CHECK(base::contains(text, "anthropic-version"));
  // The recording replays.
  models::ReplayTransport replay(d / "c.jsonl", true);
  models::AnthropicProvider p2(replay, opts(s));
  auto r = p2.send(simple_request());
  REQUIRE(r);
  CHECK(r->text() == "x");
  // Strict replay rejects a different request.
  models::ReplayTransport strict(d / "c.jsonl", true);
  models::AnthropicProvider p3(strict, opts(s));
  auto other = simple_request();
  other.max_tokens = 5;
  CHECK_FALSE(p3.send(other));
}

TEST_CASE("llm: a stopped agent does not retry (ADR 0019)") {
  int calls = 0;
  models::RetryPolicy p;
  p.jitter = false;
  p.sleep = [](std::chrono::milliseconds) { base::request_cancel(); };  // the user stops during the back-off
  auto r = models::with_retries(p, [&]() -> kk::Result<models::HttpResponse> {
    ++calls;
    return models::HttpResponse{529, {}, "overloaded"};
  });
  base::reset_cancel();
  CHECK(calls == 1);
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  // A cancelled transport error is never retried either.
  calls = 0;
  auto r2 = models::with_retries(p, [&]() -> kk::Result<models::HttpResponse> {
    ++calls;
    return kk::fail("cancelled", "stopped by the user");
  });
  CHECK(calls == 1);
  CHECK_FALSE(r2);
}

TEST_CASE("llm: invalid UTF-8 in a request is replaced, never thrown (both providers)") {
  // A Cyrillic letter cut after its lead byte, as a source file in another encoding would give.
  std::string broken = "card \xD0 end";
  models::Request req = simple_request();
  req.messages.push_back({"user", {models::ContentBlock::make_text(broken)}});
  std::string a;
  std::string o;
  CHECK_NOTHROW(a = models::AnthropicProvider::request_json(req));
  CHECK_NOTHROW(o = models::OpenAICompatProvider::request_json(req));
  // The body stays valid JSON; the bad byte became U+FFFD.
  CHECK(base::contains(json::parse(a).dump(), "card \xEF\xBF\xBD end"));
  CHECK(base::contains(json::parse(o).dump(), "card \xEF\xBF\xBD end"));
}

TEST_CASE("llm: OpenAI-compatible reasoning effort and DeepSeek reasoning_content (ADR 0020)") {
  models::Request r = simple_request();
  r.model = "deepseek-v4-pro";
  CHECK_FALSE(json::parse(models::OpenAICompatProvider::request_json(r)).contains("reasoning_effort"));
  r.effort = "low";
  CHECK(json::parse(models::OpenAICompatProvider::request_json(r))["reasoning_effort"] == "low");
  auto resp = models::OpenAICompatProvider::parse_response(
      R"({"id":"x","model":"deepseek-v4-pro","choices":[{"finish_reason":"tool_calls","message":{"role":"assistant",)"
      R"("content":"","reasoning_content":"think first","tool_calls":[{"id":"c1","type":"function","function":)"
      R"({"name":"report","arguments":"{\"status\":\"done\"}"}}]}}],"usage":{"prompt_tokens":100,"completion_tokens":50,)"
      R"("prompt_tokens_details":{"cached_tokens":60},"completion_tokens_details":{"reasoning_tokens":40}}})");
  REQUIRE_MESSAGE(resp, (resp ? "" : resp.error().str()));
  CHECK(resp->usage.reasoning_tokens == 40);
  CHECK(resp->usage.output_tokens == 50);
  CHECK(resp->usage.input_tokens == 40);
  REQUIRE(resp->content.size() == 2);
  CHECK(resp->content[0].type == models::ContentBlock::Type::Other);
  CHECK(json::parse(resp->content[0].raw_json)["text"] == "think first");
  REQUIRE(resp->tool_uses().size() == 1);
  // Not sent back (the API drops earlier reasoning): the assistant turn carries the tool call only.
  r.messages.push_back({"assistant", resp->content});
  auto body = json::parse(models::OpenAICompatProvider::request_json(r));
  const auto& a = body["messages"].back();
  CHECK_FALSE(a.contains("reasoning_content"));
  CHECK(a["tool_calls"][0]["function"]["name"] == "report");
}

TEST_CASE("llm: an assistant turn of reasoning only is not sent (the API refuses it with HTTP 400)") {
  models::Request r = simple_request();
  r.model = "deepseek-v4-pro";
  models::ContentBlock thought;
  thought.type = models::ContentBlock::Type::Other;
  thought.text = "long thinking cut at the limit";
  thought.raw_json = R"({"type":"reasoning","text":"long thinking cut at the limit"})";
  r.messages.push_back({"assistant", {thought}});
  r.messages.push_back({"user", {models::ContentBlock::make_text("decide now")}});
  auto body = json::parse(models::OpenAICompatProvider::request_json(r));
  for (const auto& m : body["messages"]) CHECK(m["role"] != "assistant");
  CHECK(body["messages"].back()["content"] == "decide now");
}

TEST_CASE("llm: CurlTransport bounds HTTP response body size and cleans up handles across threads") {
  std::string body;
  CHECK(models::CurlTransport::append_body_chunk(body, "hello", 8));
  CHECK(models::CurlTransport::append_body_chunk(body, "!", 8));
  CHECK(body == "hello!");
  CHECK_FALSE(models::CurlTransport::append_body_chunk(body, "toolong", 8));
  CHECK(body == "hello!");
  CHECK(models::CurlTransport::append_body_chunk(body, "12", 8));
  CHECK(body == "hello!12");
  CHECK_FALSE(models::CurlTransport::append_body_chunk(body, "3", 8));

#ifndef _WIN32  // the libcurl built for Windows speaks HTTP(S) only: no file:// (docs/adr/0046)
  // Verify end-to-end libcurl write callback cap on a local file:// URL and thread-safe handle cleanup.
  test::TempDir d{"curl_cap"};
  test::write(d / "big.txt", std::string(1024, 'A'));
  auto transport = std::make_unique<models::CurlTransport>();
  {
    models::HttpRequest req;
    req.url = "file://" + (d / "big.txt").string();
    req.max_response_bytes = 64;
    auto r = transport->post(req);
    REQUIRE_FALSE(r);
    CHECK(base::contains(r.error().message, "exceeds maximum size"));
  }
  std::vector<std::thread> workers;
  for (int i = 0; i < 4; ++i) {
    workers.emplace_back([&] {
      models::HttpRequest req;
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
// A tool result with one picture (the designer's screenshot, ADR 0093): "ABC" as its bytes.
models::Request picture_request() {
  models::Request r = simple_request();
  models::ContentBlock tu;
  tu.type = models::ContentBlock::Type::ToolUse;
  tu.id = "call_0";
  tu.name = "screenshot";
  tu.input_json = "{}";
  r.messages.push_back({"assistant", {tu}});
  auto res = models::ContentBlock::make_tool_result("call_0", "screenshot 1 (390x844)");
  res.images.push_back({"image/png", "QUJD", "/p/.karkas/design/T-0001/1-1-390x844.png"});
  r.messages.push_back({"user", {res}});
  return r;
}
}  // namespace

TEST_CASE("http: a file behind an address is its text, anything else than 200 is an error that says so (ADR 0105)") {
  test::FakeGetTransport http;
  http.responses["https://l.example/a.json"] = {200, {}, "text"};
  http.responses["https://l.example/none"] = {404, {}, "<html>"};
  CHECK(models::fetch_text(http, "https://l.example/a.json", 100).value_or("") == "text");
  const auto none = models::fetch_text(http, "https://l.example/none", 100);
  REQUIRE_FALSE(none);
  CHECK(none.error().message.find("404") != std::string::npos);
  CHECK(none.error().message.find("https://l.example/none") != std::string::npos);
  CHECK_FALSE(models::fetch_text(http, "https://nobody.example/", 100));
}

TEST_CASE("llm: a picture of a tool result goes to the Claude API as an image block (ADR 0093)") {
  auto body = json::parse(models::AnthropicProvider::request_json(picture_request()));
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
  auto plain = json::parse(models::AnthropicProvider::request_json(simple_request()));
  CHECK(plain["messages"][0]["content"][0]["type"] == "text");
}

TEST_CASE("llm: a picture of a tool result goes to an OpenAI-compatible API in a user message after the tool message (ADR 0093)") {
  auto body = json::parse(models::OpenAICompatProvider::request_json(picture_request()));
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
  auto body = json::parse(models::turn_request_json(picture_request(), "t-1"));
  const auto& c = body["messages"][2]["content"][0];
  CHECK(c["type"] == "tool_result");
  REQUIRE(c["images"].size() == 1);
  CHECK(c["images"][0]["path"] == "/p/.karkas/design/T-0001/1-1-390x844.png");
  CHECK(c["images"][0]["media_type"] == "image/png");
  CHECK_FALSE(c["images"][0].contains("data"));
}

TEST_CASE("mcp bridge: a turn of a conversation says that words alone are an answer (ADR 0098)") {
  auto r = simple_request();
  CHECK_FALSE(json::parse(models::turn_request_json(r, "t-1")).contains("converses"));
  r.converses = true;
  CHECK(json::parse(models::turn_request_json(r, "t-1"))["converses"] == true);
}

TEST_CASE("llm: an answer by a schema goes out as the format of the text and comes back as a call of the tool (ADR 0097)") {
  models::Request r;
  r.model = "cards";
  r.system = {models::ContentBlock::make_text("You write the FORMULA.")};
  r.tools = {{"formula", "Finish: the formula of the part.", R"({"type":"object","properties":{"gives":{"type":"array"}}})", false}};
  r.answer_schema_json = R"({"type":"object","properties":{"gives":{"type":"array","maxItems":9}}})";
  r.messages = {{"user", {models::ContentBlock::make_text("the part")}}};
  auto body = json::parse(models::OpenAICompatProvider::request_json(r));
  CHECK_FALSE(body.contains("tools"));
  CHECK(body["response_format"]["type"] == "json_schema");
  CHECK(body["response_format"]["json_schema"]["name"] == "formula");
  CHECK(body["response_format"]["json_schema"]["schema"]["properties"]["gives"]["maxItems"] == 9);
  // What holds the answer to the schema does not show it to the model: it reads what the fields mean.
  const auto system = body["messages"][0]["content"].get<std::string>();
  CHECK(system.starts_with("You write the FORMULA.\n\n"));
  CHECK(system == "You write the FORMULA.\n\n" + models::answer_rule(r.tools[0]));
  CHECK(base::contains(system, "Finish: the formula of the part."));
  CHECK(base::contains(system, R"("gives":{"type":"array"})"));

  Capture t;
  Sleeps s;
  models::OpenAIOptions o;
  o.retry = s.policy();
  models::OpenAICompatProvider p(t, o);
  auto answer = [&](const std::string& text, const char* finish = "stop") {
    t.answers.push_back({200, {}, json{{"choices", {{{"finish_reason", finish}, {"message", {{"role", "assistant"}, {"content", text}}}}}}}.dump()});
    auto got = p.send(r);
    REQUIRE_MESSAGE(got, (got ? "" : got.error().str()));
    return *got;
  };
  auto got = answer(R"({"gives": []})");
  REQUIRE(got.tool_uses().size() == 1);
  CHECK(got.tool_uses()[0]->name == "formula");
  CHECK(got.tool_uses()[0]->input_json == R"({"gives":[]})");
  CHECK(got.stop_reason == "tool_use");
  CHECK(got.text().empty());
  // A server that passes the format over in silence: the object in the words around it is taken, no object is told to the model.
  CHECK(answer("Here it is:\n```json\n{\"gives\": [1]}\n```\n").tool_uses()[0]->input_json == R"({"gives":[1]})");
  CHECK(json::parse(answer("I cannot say").tool_uses()[0]->input_json)["_unparsed"] == "I cannot say");
  // Cut at the limit: no answer, the run hears why.
  const auto cut = answer(R"({"gives": [{"claim")", "length");
  CHECK(cut.stop_reason == "max_tokens");
  CHECK(cut.tool_uses().empty());

  // An answer that was refused goes back as text, for no tool was called.
  r.messages.push_back({"assistant", got.content});
  r.messages.push_back({"user", {models::ContentBlock::make_tool_result(got.tool_uses()[0]->id, "- it says nothing", true)}});
  body = json::parse(models::OpenAICompatProvider::request_json(r));
  REQUIRE(body["messages"].size() == 4);
  CHECK(body["messages"][2] == json{{"role", "assistant"}, {"content", R"({"gives":[]})"}});
  CHECK(body["messages"][3] == json{{"role", "user"}, {"content", "ERROR: - it says nothing"}});
}
