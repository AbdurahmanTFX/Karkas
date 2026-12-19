#include "tool_answers.hpp"

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>

#include "kk/agents/types.hpp"
#include "kk/core/error.hpp"
#include "kk/core/json_text.hpp"
#include "kk/index/index.hpp"
#include "kk/index/views.hpp"

namespace kk::agents {

using json = nlohmann::json;

ToolOutcome ok(std::string s) { return {std::move(s), false, false}; }

ToolOutcome err(std::string s) { return {std::move(s), true, false}; }

ToolOutcome done(std::string s) { return {std::move(s), false, true}; }

ToolOutcome from(const kk::Result<std::string>& r) { return r ? ok(*r) : err(r.error().message); }

json parse_input(const ToolCall& c, bool& bad) {
  auto j = json::parse(c.input_json.empty() ? "{}" : c.input_json, nullptr, false);
  bad = j.is_discarded() || !j.is_object() || j.contains("_unparsed");
  return bad ? json::object() : j;
}

std::optional<ToolOutcome> query_tool(index::Index& idx, const std::string& name, const json& in, const std::string& scope) {
  if (name == "view") {
    std::string b = core::json_text(in, "block");
    if (b.empty()) b = scope;
    int level = in.value("level", 0);
    if (b.empty() || b == "root") return ok(index::Views(idx).overview());
    if (level == 0) {
      auto snap = idx.snapshot();
      const auto* row = snap.block(b);
      level = row != nullptr && row->kind == "group" ? 1 : 2;
    }
    return from(index::Views(idx).view(b, level));
  }
  if (name == "neighbors") {
    std::string dir = core::json_text(in, "dir");
    return from(index::Views(idx).neighbors(core::json_text(in, "block"), core::json_text(in, "kind"), dir.empty() ? "both" : dir));
  }
  if (name == "dependents") return from(index::Views(idx).dependents(core::json_text(in, "block")));
  if (name == "path") return from(index::Views(idx).path(core::json_text(in, "from"), core::json_text(in, "to")));
  if (name == "search") return ok(index::Views(idx).search(core::json_text(in, "text")));
  if (name == "history") return from(index::Views(idx).history(core::json_text(in, "block"), in.value("n", 10)));
  if (name == "status") return from(index::Views(idx).status(core::json_text(in, "block")));
  if (name == "probes") return ok(index::Views(idx).probes(core::json_text(in, "target")));
  return std::nullopt;
}

}  // namespace kk::agents
