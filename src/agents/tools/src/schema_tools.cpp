#include "kk/agents/schema_tools.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/tool_defs.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

using json = nlohmann::json;

SchemaToolHost::SchemaToolHost(analysis::Index& idx, Role role, std::string scope, SchemaCallbacks cb)
    : idx_(idx), role_(role), scope_(std::move(scope)), cb_(std::move(cb)) {}

std::vector<Tool> SchemaToolHost::tools() const {
  std::vector<std::string> names = {"view", "neighbors", "dependents", "path", "search", "history", "status", "dispatch"};
  // Probe summaries only when the project has any: an empty tool is a step spent for nothing.
  if (!idx_.snapshot().probes.empty()) names.insert(names.end() - 1, "probes");
  if (cb_.ask) names.push_back("ask");
  if (cb_.run_tests) names.push_back("run_tests");
  if (role_ == Role::Orchestrator) {
    names.push_back("removal_impact");
    names.push_back("propose_change");
    names.push_back("ksl_reference");
    names.push_back("close");
    names.push_back("escalate");
  } else {
    names.push_back("report_navigator");
  }
  std::vector<Tool> out;
  for (const auto& n : names) out.push_back(tool_def(n));
  const auto* schema = idx_.schema();
  return schema != nullptr ? in_own_folders(std::move(out), schema->project.dirs) : out;
}

namespace {

// The `next` steps of a plan: known blocks inside the project, each once, none that answered in this
// run, at most 8. Empty when fine.
std::string plan_error(analysis::Index& idx, const SchemaCallbacks& cb, const json& in, const std::string& first) {
  if (!in.contains("next") || in["next"].is_null()) return {};
  if (!in["next"].is_array()) return "next must be a list of {block, difficulty, why}";
  if (!cb.plans) return "next is for a feature planned by the orchestrator; dispatch one block";
  if (in["next"].size() > 8) return "at most 8 blocks in next; plan the rest after them";
  auto snap = idx.snapshot();
  std::set<std::string> seen;
  if (!first.empty()) seen.insert(first);
  for (const auto& step : in["next"]) {
    if (!step.is_object()) return "each step of next is {block, difficulty, why}";
    std::string b = base::json_text(step, "block");
    if (snap.block(b) == nullptr) return fmt::format("next: unknown block '{}'", b);
    if (!project::in_scope(cb.limit, b)) {
      return fmt::format("next: the human limited this ticket to {}; {} is outside", base::join(cb.limit, ", "), b);
    }
    if (cb.unfit) {
      if (auto why = cb.unfit(b); !why.empty()) return "next: " + why;
    }
    if (!seen.insert(b).second) return fmt::format("next: {} is planned twice", b);
    auto d = base::json_text(step, "difficulty");
    if (d != "S" && d != "M" && d != "L") return fmt::format("next: difficulty of {} must be S, M or L", b);
    if (cb.excluded) {
      if (auto why = cb.excluded(b); !why.empty()) return fmt::format("next: {} already answered in this run ({})", b, why);
    }
  }
  return {};
}

}  // namespace

ToolOutcome SchemaToolHost::dispatch(const nlohmann::json& in) const {
  auto snap = idx_.snapshot();
  std::string b = base::json_text(in, "block");
  if (snap.block(b) == nullptr) return err(fmt::format("unknown block '{}'", b));
  std::string scope = scope_ == "root" ? "" : scope_;
  if (b == scope || !analysis::Snapshot::under(scope, b)) {
    return err(fmt::format("dispatch must name a block inside {}", scope.empty() ? "the project" : scope));
  }
  if (!project::in_scope(cb_.limit, b)) {
    return err(fmt::format("the human limited this ticket to {} (and the blocks inside): dispatch one of them, or escalate "
                           "when the request needs a block outside",
                           base::join(cb_.limit, ", ")));
  }
  if (cb_.unfit) {
    if (auto why = cb_.unfit(b); !why.empty()) return err(why);
  }
  if (cb_.excluded) {
    if (auto why = cb_.excluded(b); !why.empty()) {
      return err(fmt::format("{} already answered in this run ({}); sending it the same ticket again changes nothing. "
                             "Pick another block{}.",
                             b, why,
                             role_ == Role::Orchestrator ? ", propose_change, escalate to the human or close"
                                                         : ", or report not_here"));
    }
  }
  auto diff = base::json_text(in, "difficulty");
  if (diff != "S" && diff != "M" && diff != "L") return err("difficulty must be S, M or L");
  if (base::json_text(in, "why").size() > 200) return err("why must be at most 20 words");
  if (in.contains("new_facts") && in["new_facts"].is_array() && in["new_facts"].size() > 2) return err("at most 2 new facts");
  if (auto why = plan_error(idx_, cb_, in, b); !why.empty()) return err(why);
  return done("dispatched to " + b);
}

ToolOutcome SchemaToolHost::propose(const nlohmann::json& in) const {
  auto d = edit::parse_diff(base::json_text(in, "diff"));
  if (!d) return err(d.error().message);
  if (d->empty()) return err("the diff is empty");
  // The same checks as a worker's proposal: a diff that changes no card or breaks the
  // schema is refused here, so the model corrects it now and not the human at approval.
  if (cb_.check_change) {
    if (auto why = cb_.check_change(base::json_text(in, "diff")); !why.empty()) return err("the change cannot be proposed: " + why);
  }
  if (auto why = plan_error(idx_, cb_, in, ""); !why.empty()) return err(why);
  return done("change proposed");
}

ToolOutcome SchemaToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (auto q = query_tool(idx_, c.name, in, scope_)) return *q;
  if (c.name == "removal_impact" && role_ == Role::Orchestrator) {
    return from(analysis::Views(idx_).removal_impact(base::json_text(in, "target"), base::json_text(in, "kind"), cb_.analyzer));
  }
  if (c.name == "ksl_reference" && role_ == Role::Orchestrator) {
    const auto* schema = idx_.schema();
    return ok(project::in_own_folders(std::string(base::templates::get("prompts/ksl_reference.txt").value_or("")) + "\n" +
                                          std::string(base::templates::get("prompts/ksl_change_example.txt").value_or("")),
                                      schema != nullptr ? schema->project.dirs : project::Dirs{}));
  }
  if (c.name == "dispatch") return dispatch(in);
  if (c.name == "ask" && cb_.ask) return waited([&] { return ok(cb_.ask(base::json_text(in, "block"), base::json_text(in, "question"))); });
  if (c.name == "run_tests" && cb_.run_tests) return waited([&] { return ok(cb_.run_tests(base::json_text(in, "block"))); });
  if (c.name == "propose_change" && role_ == Role::Orchestrator) return propose(in);
  if (c.name == "close" && role_ == Role::Orchestrator) return done("closed");
  if (c.name == "escalate" && role_ == Role::Orchestrator) {
    if (base::trim(base::json_text(in, "note")).empty()) return err("say what the human must do in note");
    return done("given to the human");
  }
  if (c.name == "report" && role_ == Role::Navigator) {
    if (base::json_text(in, "status") != "not_here") return err("a navigator reports only status=not_here");
    return done("sent back up");
  }
  return err("unknown tool " + c.name);
}

std::unique_ptr<IToolHost> schema_tools(analysis::Index& idx, Role role, std::string scope, SchemaCallbacks cb) {
  return std::make_unique<SchemaToolHost>(idx, role, std::move(scope), std::move(cb));
}

}  // namespace kk::agents
