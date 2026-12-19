#include "kk/agents/adapt_tools.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/tool_defs.hpp"
#include "kk/agents/types.hpp"
#include "kk/core/json_text.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/index/index.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

AdaptToolHost::AdaptToolHost(index::Index& idx, const core::Schema& schema, std::string group, bool direct)
    : idx_(idx), root_(schema.root), group_(group == "root" ? std::string() : std::move(group)), direct_(direct) {
  for (const auto& b : schema.blocks) {
    if (!group_.empty() && !core::Schema::is_under(group_, b.id)) continue;
    for (const auto& f : b.file_list()) files_.insert(f);
  }
}

std::vector<Tool> AdaptToolHost::tools() const {
  std::vector<Tool> out;
  if (!direct_) {
    out.push_back(tool_def("view"));
    auto rf = tool_def("read_file");
    rf.description = "Read a code file of a block inside the group (project-relative path as the cards list it).";
    out.push_back(rf);
  }
  out.push_back(tool_def("submit_adaptation"));
  return out;
}

ToolOutcome AdaptToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (c.name == "submit_adaptation") {
    script_ = core::json_text(in, "script");
    guarantees_ = core::json_text(in, "guarantees");
    report_ = core::json_text(in, "report");
    return done("submitted");
  }
  if (direct_) return err("only submit_adaptation is available");
  if (c.name == "view") {
    if (auto q = query_tool(idx_, c.name, in, group_)) return *q;
  }
  if (c.name == "read_file") {
    std::string path = core::json_text(in, "path");
    if (!files_.contains(path)) return err("not a file of a block in this group: " + path);
    auto text = core::read_file(root_ / path);
    if (!text) return err(text.error().message);
    reads_.push_back(path);
    auto lines = core::split(*text, '\n', false);
    int offset = std::max(1, in.value("offset", 1));
    int limit = std::clamp(in.value("limit", 300), 1, 400);
    std::string out;
    for (int i = offset; i < offset + limit && i <= static_cast<int>(lines.size()); ++i) out += lines[static_cast<std::size_t>(i - 1)] + "\n";
    if (offset + limit <= static_cast<int>(lines.size())) out += fmt::format("... ({} lines in all)\n", lines.size());
    return ok(out);
  }
  return err("unknown tool " + c.name);
}

}  // namespace kk::agents
