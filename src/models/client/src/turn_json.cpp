#include "kk/models/turn_json.hpp"

#include <cctype>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/models/types.hpp"

namespace kk::models {

using json = nlohmann::json;

namespace {

json block_json(const ContentBlock& b) {
  switch (b.type) {
    case ContentBlock::Type::Text:
      return {{"type", "text"}, {"text", b.text}};
    case ContentBlock::Type::ToolUse:
      return {{"type", "tool_use"}, {"id", b.id}, {"name", b.name}, {"input", json::parse(b.input_json, nullptr, false)}};
    case ContentBlock::Type::ToolResult: {
      json j = {{"type", "tool_result"}, {"tool_use_id", b.tool_use_id}, {"content", b.text}, {"is_error", b.is_error}};
      // A picture is named by its file: the client gets it from there (docs/adr/0093).
      for (const auto& im : b.images) {
        if (!im.path.empty()) j["images"].push_back({{"media_type", im.media_type}, {"path", im.path}});
      }
      return j;
    }
    case ContentBlock::Type::Other:
      break;
  }
  return nullptr;
}

}  // namespace

std::string turn_request_json(const Request& req, const std::string& id) {
  std::string system;
  for (const auto& b : req.system) {
    if (b.type != ContentBlock::Type::Text) continue;
    if (!system.empty()) system += "\n\n";
    system += b.text;
  }
  json tools = json::array();
  for (const auto& t : req.tools) {
    tools.push_back({{"name", t.name}, {"description", t.description}, {"input_schema", json::parse(t.input_schema_json, nullptr, false)}});
  }
  json messages = json::array();
  for (const auto& m : req.messages) {
    json content = json::array();
    for (const auto& b : m.content) {
      if (auto j = block_json(b); !j.is_null()) content.push_back(std::move(j));
    }
    messages.push_back({{"role", m.role}, {"content", std::move(content)}});
  }
  json j = {{"id", id}, {"model", req.model}, {"system", system}, {"tools", tools}, {"messages", messages}};
  if (req.converses) j["converses"] = true;
  return base::dump_json(j);
}

Result<Response> turn_response(const std::string& answer_json, const std::string& id, const std::string& model) {
  auto j = json::parse(answer_json, nullptr, false);
  if (!j.is_object()) return kk::fail("mcp", "the answer of turn " + id + " is not a JSON object");
  Response r;
  r.id = id;
  r.model = model;
  if (auto t = base::json_str(j, "text"); !base::trim(t).empty()) r.content.push_back(ContentBlock::make_text(t));
  int n = 0;
  if (j.contains("calls") && j["calls"].is_array()) {
    for (const auto& c : j["calls"]) {
      if (!c.is_object() || base::json_str(c, "name").empty()) continue;
      ContentBlock b;
      b.type = ContentBlock::Type::ToolUse;
      b.name = base::json_str(c, "name");
      b.id = base::json_str(c, "id").empty() ? fmt::format("mcp_{}_{}", id, ++n) : base::json_str(c, "id");
      // An identifier the engine can send back: letters, digits, '_' and '-'.
      for (auto& ch : b.id) {
        if (!(std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '-')) ch = '_';
      }
      json input = c.contains("input") ? c["input"] : json::object();
      if (input.is_string()) input = json::parse(input.get<std::string>(), nullptr, false);  // a client may send it as text
      if (!input.is_object()) input = json::object();
      b.input_json = base::dump_json(input);
      r.content.push_back(std::move(b));
    }
  }
  r.stop_reason = r.tool_uses().empty() ? "end_turn" : "tool_use";
  return r;
}

}  // namespace kk::models
