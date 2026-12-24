#include "kk/models/types.hpp"

#include <string>
#include <utility>
#include <vector>

namespace kk::models {

ContentBlock ContentBlock::make_text(std::string t, bool cache) {
  ContentBlock b;
  b.type = Type::Text;
  b.text = std::move(t);
  b.cache = cache;
  return b;
}

ContentBlock ContentBlock::make_tool_result(std::string id, std::string content, bool is_error) {
  ContentBlock b;
  b.type = Type::ToolResult;
  b.tool_use_id = std::move(id);
  b.text = std::move(content);
  b.is_error = is_error;
  return b;
}

std::string answer_rule(const ToolDef& t) {
  return "Your answer is one JSON object and nothing else, no word before or after it: the input of `" + t.name + "`. " + t.description + " Its JSON schema:\n" + t.input_schema_json;
}

Usage& Usage::operator+=(const Usage& o) {
  input_tokens += o.input_tokens;
  output_tokens += o.output_tokens;
  cache_write_tokens += o.cache_write_tokens;
  cache_write_1h_tokens += o.cache_write_1h_tokens;
  cache_read_tokens += o.cache_read_tokens;
  reasoning_tokens += o.reasoning_tokens;
  return *this;
}

std::string Response::text() const {
  std::string out;
  for (const auto& b : content) {
    if (b.type == ContentBlock::Type::Text) {
      if (!out.empty()) out += "\n";
      out += b.text;
    }
  }
  return out;
}

std::vector<const ContentBlock*> Response::tool_uses() const {
  std::vector<const ContentBlock*> out;
  for (const auto& b : content) {
    if (b.type == ContentBlock::Type::ToolUse) out.push_back(&b);
  }
  return out;
}

}  // namespace kk::models
