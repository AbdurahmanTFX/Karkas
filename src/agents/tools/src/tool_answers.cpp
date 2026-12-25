#include "tool_answers.hpp"

#include <chrono>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>

#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"

namespace kk::agents {

using json = nlohmann::json;

ToolOutcome ok(std::string s) { return {std::move(s), false, false}; }

ToolOutcome err(std::string s) { return {std::move(s), true, false}; }

ToolOutcome done(std::string s) { return {std::move(s), false, true}; }

ToolOutcome from(const Result<std::string>& r) { return r ? ok(*r) : err(r.error().message); }

ToolOutcome waited(const std::function<ToolOutcome()>& work) {
  const auto from = std::chrono::steady_clock::now();
  auto out = work();
  out.held = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from);
  return out;
}

json parse_input(const ToolCall& c, bool& bad) {
  auto j = json::parse(c.input_json.empty() ? "{}" : c.input_json, nullptr, false);
  bad = j.is_discarded() || !j.is_object() || j.contains("_unparsed");
  return bad ? json::object() : j;
}

std::optional<ToolOutcome> query_tool(analysis::Index& idx, const std::string& name, const json& in, const std::string& scope) {
  if (name == "view") {
    std::string b = base::json_text(in, "block");
    if (b.empty()) b = scope;
    int level = in.value("level", 0);
    if (b.empty() || b == "root") return ok(analysis::Views(idx).overview());
    if (level == 0) {
      auto snap = idx.snapshot();
      const auto* row = snap.block(b);
      level = row != nullptr && row->kind == "group" ? 1 : 2;
    }
    return from(analysis::Views(idx).view(b, level));
  }
  if (name == "neighbors") {
    std::string dir = base::json_text(in, "dir");
    return from(analysis::Views(idx).neighbors(base::json_text(in, "block"), base::json_text(in, "kind"), dir.empty() ? "both" : dir));
  }
  if (name == "dependents") return from(analysis::Views(idx).dependents(base::json_text(in, "block")));
  if (name == "path") return from(analysis::Views(idx).path(base::json_text(in, "from"), base::json_text(in, "to")));
  if (name == "search") return ok(analysis::Views(idx).search(base::json_text(in, "text")));
  if (name == "history") return from(analysis::Views(idx).history(base::json_text(in, "block"), in.value("n", 10)));
  if (name == "status") return from(analysis::Views(idx).status(base::json_text(in, "block")));
  if (name == "probes") return ok(analysis::Views(idx).probes(base::json_text(in, "target")));
  return std::nullopt;
}

}  // namespace kk::agents
