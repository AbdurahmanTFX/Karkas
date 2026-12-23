// OpenAI-compatible chat completions client (local models through Ollama etc., 9.8):
// POST {base_url}/chat/completions with function calling.
#include <memory>
#include <fmt/format.h>

#include <nlohmann/json.hpp>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/models/http.hpp"
#include "kk/models/provider.hpp"
#include "kk/models/types.hpp"

namespace kk::models {

using json = nlohmann::json;

namespace {

// The text of the answer stands for the call of the one tool there is (docs/adr/0097).
bool by_schema(const Request& req) { return !req.answer_schema_json.empty() && req.tools.size() == 1; }

json schema_of(const std::string& text) {
  auto j = json::parse(text, nullptr, false);
  return j.is_discarded() ? json::object() : j;
}

// Such an answer as the call it stands for. A server that knows no such format may have let words stand around the object.
void as_call(Response& r, const std::string& tool) {
  const auto text = r.text();
  if (text.empty() || r.stop_reason == "max_tokens") return;  // half an object says nothing
  ContentBlock b;
  b.type = ContentBlock::Type::ToolUse;
  b.id = "answer";
  b.name = tool;
  const auto from = text.find('{'), to = text.rfind('}');
  const auto j = from == std::string::npos || to == std::string::npos || to < from ? json() : json::parse(text.substr(from, to - from + 1), nullptr, false);
  b.input_json = base::dump_json(j.is_object() ? j : json{{"_unparsed", text}});  // the agent loop reports it as a tool error
  std::erase_if(r.content, [](const ContentBlock& c) { return c.type == ContentBlock::Type::Text; });
  r.content.push_back(std::move(b));
  r.stop_reason = "tool_use";
}

}  // namespace

OpenAICompatProvider::OpenAICompatProvider(IHttpTransport& http, OpenAIOptions opts) : http_(http), opts_(std::move(opts)) {}

std::string OpenAICompatProvider::request_json(const Request& req) {
  json j;
  j["model"] = req.model;
  // 0 = no limit from karkas: the provider's own maximum (DeepSeek allows very long answers).
  if (req.max_tokens > 0) j["max_tokens"] = req.max_tokens;
  // Reasoning effort (DeepSeek, OpenAI: low | high | max); sent only when configured, so a
  // backend that does not know the field never sees it.
  if (!req.effort.empty()) j["reasoning_effort"] = req.effort;
  json msgs = json::array();
  std::string sys;
  for (const auto& b : req.system) {
    if (b.type == ContentBlock::Type::Text) sys += (sys.empty() ? "" : "\n\n") + b.text;
  }
  if (by_schema(req)) sys += (sys.empty() ? "" : "\n\n") + answer_rule(req.tools[0]);
  if (!sys.empty()) msgs.push_back({{"role", "system"}, {"content", sys}});
  for (const auto& m : req.messages) {
    if (m.role == "assistant") {
      json a = {{"role", "assistant"}};
      std::string text;
      json calls = json::array();
      for (const auto& b : m.content) {
        if (b.type == ContentBlock::Type::Text) text += b.text;
        if (b.type == ContentBlock::Type::ToolUse && by_schema(req)) {
          text += b.input_json;
        } else if (b.type == ContentBlock::Type::ToolUse) {
          calls.push_back({{"id", b.id}, {"type", "function"}, {"function", {{"name", b.name}, {"arguments", b.input_json}}}});
        }
      }
      // A turn that was only hidden reasoning (cut at the output limit) has neither content nor
      // tool calls: the API refuses such a message (HTTP 400), so it is left out.
      if (text.empty() && calls.empty()) continue;
      a["content"] = text.empty() ? json(nullptr) : json(text);
      if (!calls.empty()) a["tool_calls"] = calls;
      msgs.push_back(std::move(a));
      continue;
    }
    std::string text;
    std::vector<const Image*> images;
    for (const auto& b : m.content) {
      if (b.type == ContentBlock::Type::ToolResult) {
        const auto said = (b.is_error ? "ERROR: " : "") + b.text;
        if (by_schema(req)) text += (text.empty() ? "" : "\n\n") + said;
        else msgs.push_back({{"role", "tool"}, {"tool_call_id", b.tool_use_id}, {"content", said}});
        for (const auto& im : b.images) images.push_back(&im);
      } else if (b.type == ContentBlock::Type::Text) {
        text += (text.empty() ? "" : "\n\n") + b.text;
      }
    }
    if (!images.empty()) {
      // A tool message carries only text: its pictures follow in a user message (docs/adr/0093).
      json parts = json::array({{{"type", "text"}, {"text", "The pictures of the tool results above, in order." + (text.empty() ? "" : "\n\n" + text)}}});
      for (const auto* im : images) {
        parts.push_back({{"type", "image_url"}, {"image_url", {{"url", "data:" + im->media_type + ";base64," + im->data}}}});
      }
      msgs.push_back({{"role", "user"}, {"content", std::move(parts)}});
    } else if (!text.empty()) {
      msgs.push_back({{"role", "user"}, {"content", text}});
    }
  }
  j["messages"] = std::move(msgs);
  if (by_schema(req)) {
    j["response_format"] = {{"type", "json_schema"}, {"json_schema", {{"name", req.tools[0].name}, {"schema", schema_of(req.answer_schema_json)}}}};
  } else if (!req.tools.empty()) {
    json tools = json::array();
    for (const auto& t : req.tools) {
      tools.push_back({{"type", "function"}, {"function", {{"name", t.name}, {"description", t.description}, {"parameters", schema_of(t.input_schema_json)}}}});
    }
    j["tools"] = std::move(tools);
  }
  // Invalid UTF-8 (a source file in another encoding, a model's output) must not abort the
  // process: it is replaced by U+FFFD.
  return base::dump_json(j);
}

Result<Response> OpenAICompatProvider::parse_response(const std::string& body) {
  json j;
  try {
    j = json::parse(body);
  } catch (const json::exception& e) {
    return kk::fail("llm", std::string("invalid JSON: ") + e.what());
  }
  if (j.contains("error")) {
    const auto& e = j["error"];
    return kk::fail("llm", e.is_object() ? e.value("message", e.dump()) : e.dump());
  }
  Response r;
  r.id = j.value("id", "");
  r.model = j.value("model", "");
  if (!j.contains("choices") || j["choices"].empty()) return kk::fail("llm", "response has no choices");
  const auto& ch = j["choices"][0];
  std::string finish = ch.value("finish_reason", "");
  r.stop_reason = finish == "tool_calls" ? "tool_use" : finish == "length" ? "max_tokens" : "end_turn";
  const auto& msg = ch.value("message", json::object());
  // Hidden reasoning (DeepSeek reasoning_content): kept for the run journal only. It is not
  // sent back: the API drops the reasoning of earlier turns (the prompt does not grow with it).
  if (msg.contains("reasoning_content") && msg["reasoning_content"].is_string() &&
      !msg["reasoning_content"].get<std::string>().empty()) {
    ContentBlock b;
    b.type = ContentBlock::Type::Other;
    b.text = msg["reasoning_content"].get<std::string>();
    b.raw_json = base::dump_json(json{{"type", "reasoning"}, {"text", b.text}});
    r.content.push_back(std::move(b));
  }
  if (msg.contains("content") && msg["content"].is_string() && !msg["content"].get<std::string>().empty()) {
    r.content.push_back(ContentBlock::make_text(msg["content"].get<std::string>()));
  }
  for (const auto& c : msg.value("tool_calls", json::array())) {
    ContentBlock b;
    b.type = ContentBlock::Type::ToolUse;
    b.id = c.value("id", "");
    b.name = c.contains("function") ? c["function"].value("name", "") : "";
    std::string args = c.contains("function") ? c["function"].value("arguments", "{}") : "{}";
    try {
      b.input_json = json::parse(args.empty() ? "{}" : args).dump();
    } catch (const json::exception&) {
      b.input_json = json{{"_unparsed", args}}.dump();  // the agent loop reports it as a tool error
    }
    r.content.push_back(std::move(b));
  }
  if (!r.tool_uses().empty()) r.stop_reason = "tool_use";
  if (j.contains("usage")) {
    const auto& u = j["usage"];
    r.usage.input_tokens = u.value("prompt_tokens", std::int64_t{0});
    r.usage.output_tokens = u.value("completion_tokens", std::int64_t{0});
    if (u.contains("prompt_tokens_details") && u["prompt_tokens_details"].is_object()) {
      r.usage.cache_read_tokens = u["prompt_tokens_details"].value("cached_tokens", std::int64_t{0});
      r.usage.input_tokens -= r.usage.cache_read_tokens;
    }
    if (u.contains("completion_tokens_details") && u["completion_tokens_details"].is_object()) {
      r.usage.reasoning_tokens = u["completion_tokens_details"].value("reasoning_tokens", std::int64_t{0});
    }
  }
  return r;
}

Result<Response> OpenAICompatProvider::send(const Request& req) {
  HttpRequest h;
  h.url = opts_.base_url + "/chat/completions";
  h.body = request_json(req);
  h.timeout_s = opts_.timeout_s;
  h.headers = {{"content-type", "application/json"}};
  if (!opts_.api_key.empty()) h.headers.emplace_back("authorization", "Bearer " + opts_.api_key);
  int attempts = 0;
  auto r = with_retries(opts_.retry, [&] { return http_.post(h); }, &attempts);
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("http", fmt::format("HTTP {}: {}", r->status, r->body.substr(0, 300)));
  auto resp = parse_response(r->body);
  if (resp) resp->http_attempts = attempts;
  if (resp && by_schema(req)) as_call(*resp, req.tools[0].name);
  return resp;
}

Result<std::int64_t> OpenAICompatProvider::count_tokens(const Request& req) {
  return static_cast<std::int64_t>(base::estimate_tokens(request_json(req)));
}

std::unique_ptr<IProvider> openai_compatible(IHttpTransport& http, OpenAIOptions opts) {
  return std::make_unique<OpenAICompatProvider>(http, std::move(opts));
}

}  // namespace kk::models
