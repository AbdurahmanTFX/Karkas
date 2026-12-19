#include "kk/agents/tools.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include <regex>

#include "kk/agents/changes.hpp"
#include "kk/agents/repair.hpp"
#include "kk/code/drift.hpp"
#include "kk/core/compare.hpp"
#include "kk/core/handed.hpp"
#include "kk/core/json_text.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/piece.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/code_files.hpp"
#include "kk/index/views.hpp"
#include "kk/runner/process.hpp"
#include "kk/templates.hpp"

namespace kk::agents {

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

json str(const char* d) { return {{"type", "string"}, {"description", d}}; }
// The plan of a feature: the blocks that follow the first one, in order (orchestrator).
json plan_steps() {
  return {{"type", "array"},
          {"maxItems", 8},
          {"description", "blocks that follow, in order: {block, difficulty S|M|L, why}"},
          {"items",
           {{"type", "object"},
            {"properties", {{"block", {{"type", "string"}}}, {"difficulty", {{"type", "string"}, {"enum", {"S", "M", "L"}}}},
                            {"why", {{"type", "string"}, {"maxLength", 160}}}}},
            {"required", {"block", "difficulty", "why"}}}}};
}
json obj(json props, std::vector<std::string> required = {}) {
  json j = {{"type", "object"}, {"properties", std::move(props)}};
  if (!required.empty()) j["required"] = required;
  return j;
}

const std::map<std::string, std::pair<std::string, json>>& defs() {
  static const std::map<std::string, std::pair<std::string, json>> d = {
      {"submit_adaptation",
       {"Submit the adaptation of the group; ends the run. script: one edit per line — purpose <id> <text> | rename <id> "
        "<new_name> | add-group <id> <purpose> | move <id> <group|root>. guarantees: one per line — inv <block> <text> "
        "(a behaviour a test can check). report: two or three sentences on what you changed and why.",
        obj({{"script", str("edit lines, one per line")},
             {"guarantees", str("inv lines, one per line (may be empty)")},
             {"report", str("short summary")}},
            {"script"})}},
      {"view", {"KSL view of a block: L1 for a group, L2 for a leaf (card + neighbor ports).",
                obj({{"block", str("block id")}, {"level", {{"type", "integer"}, {"enum", {1, 2}}}}}, {"block"})}},
      {"neighbors", {"Links crossing the boundary of a block.",
                     obj({{"block", str("block id")},
                          {"kind", {{"type", "string"}, {"enum", {"data", "event", "call", "state", "use"}}}},
                          {"dir", {{"type", "string"}, {"enum", {"in", "out", "both"}}}}},
                         {"block"})}},
      {"dependents", {"Blocks that depend on the interface of a block.", obj({{"block", str("block id")}}, {"block"})}},
      {"path", {"Chain of links between two blocks.", obj({{"from", str("block id")}, {"to", str("block id")}}, {"from", "to"})}},
      {"removal_impact",
       {"Dry run before removing a block or the links a->b: the links cut, the code outside that still uses it, the new "
        "issues and the diff that removes it.",
        obj({{"target", str("block id, or a->b")},
             {"kind", {{"type", "string"}, {"enum", {"data", "event", "call", "state", "use"}}}}},
            {"target"})}},
      {"search", {"Full-text search over purposes, invariants and history.", obj({{"text", str("words")}}, {"text"})}},
      {"history", {"Recent bug/fix history of a block.",
                   obj({{"block", str("block id")}, {"n", {{"type", "integer"}, {"minimum", 1}, {"maximum", 30}}}}, {"block"})}},
      {"status", {"Statuses, failing tests and drift of a block (or of the project).", obj({{"block", str("block id, optional")}})}},
      {"probes", {"Probe summaries (numbers, not logs) for a block or a link a->b.", obj({{"target", str("block id or a->b")}})}},
      {"dispatch",
       {"Send the ticket down to a child block with your trail entry. A feature over several blocks: list the blocks "
        "that follow in next, in order; the program sends them one after another.",
        obj({{"block", str("child block id")},
             {"suspect", {{"type", "array"}, {"items", {{"type", "string"}}}}},
             {"ruled_out", {{"type", "array"}, {"items", {{"type", "string"}}}}},
             {"difficulty", {{"type", "string"}, {"enum", {"S", "M", "L"}}}},
             {"why", {{"type", "string"}, {"maxLength", 160}}},
             {"new_facts", {{"type", "array"}, {"items", {{"type", "string"}}}, {"maxItems", 2}}},
             {"next", plan_steps()}},
            {"block", "difficulty", "why"})}},
      {"ask", {"Ask one short question to the agent of a child block; you get only its answer (<= 80 tokens), of a small block its code.",
               obj({{"block", str("child block id")}, {"question", str("one question")}}, {"block", "question"})}},
      {"run_tests", {"Build and run the tests of a block subtree; returns a compact summary.", obj({{"block", str("block id")}}, {"block"})}},
      {"propose_change",
       {"Propose new blocks, ports, links or constants as a KSL diff (approved by the human, or at once in Auto). next: "
        "the blocks to send after the approval, in order.",
        obj({{"reason", str("one line")},
             {"diff", str("KSL diff: '+ @block x.y' then '+ purpose ...' lines; '~ @block z' then '+ line' / '- line'; "
                          "'+ const <name> <C++ type> <value> # note' adds a constant to the api/ of the selected block")},
             {"next", plan_steps()}},
            {"reason", "diff"})}},
      {"ksl_reference", {"The whole KSL syntax of cards and change diffs, with an example change.", obj(json::object())}},
      {"close", {"Close the ticket: no work needed (duplicate, not a bug, done already) or the work is complete.",
                 obj({{"verdict", {{"type", "string"}, {"enum", {"done", "not_a_bug", "duplicate", "wont_fix"}}}},
                      {"note", {{"type", "string"}, {"maxLength", 200}}}},
                     {"verdict"})}},
      {"escalate", {"Give the ticket to the human when no agent can go on (for example a change of a type in a "
                    "frozen api/ that no card diff expresses). Say exactly what the human must do.",
                    obj({{"note", {{"type", "string"}, {"maxLength", 300}}}}, {"note"})}},
      {"report_leaf",
       {"Finish your work and report to the level above.",
        obj({{"status", {{"type", "string"},
                         {"enum", {"fixed", "done", "failed", "needs_contract_change", "needs_info", "not_here", "needs_tester"}}}},
             {"cause", {{"type", "string"}, {"maxLength", 200}}},
             {"fix", {{"type", "string"}, {"maxLength", 200}}},
             {"files", {{"type", "array"}, {"items", {{"type", "string"}}}}},
             {"tests", {{"type", "string"}, {"maxLength", 120}}},
             {"api", {{"type", "string"}, {"enum", {"unchanged", "changed", "change_requested"}}}},
             {"proposal", str("KSL diff if a contract change is requested")},
             {"left", {{"type", "array"},
                       {"maxItems", 6},
                       {"description", "what other blocks must still do before this request works; their workers get it. Leave it out when "
                                       "nothing is missing"},
                       {"items", obj({{"block", str("block id")}, {"what", {{"type", "string"}, {"maxLength", 200}}}}, {"block", "what"})}}}},
            {"status"})}},
      {"report_navigator", {"The cause is outside your block: send the ticket back up.",
                            obj({{"status", {{"type", "string"}, {"enum", {"not_here"}}}},
                                 {"cause", {{"type", "string"}, {"maxLength", 200}}}},
                                {"status", "cause"})}},
      {"report_architect", {"Finish the design step.",
                            obj({{"status", {{"type", "string"}, {"enum", {"done", "failed"}}}},
                                 {"summary", {{"type", "string"}, {"maxLength", 300}}},
                                 {"map", str("with a prototype: blocks of the prototype you renamed, one 'prototype_id -> block_id' per line")},
                                 {"deviations", str("with a prototype: why a block or dependency of it is not kept, naming it")}},
                                {"status"})}},
      {"propose_alternative",
       {"With a prototype: a better variant of a critical place of the human's prototype (a cycle, a block with two jobs, "
        "a missing piece), as a KSL diff over the cards you wrote. Stored as a change the human approves or rejects; your "
        "cards stay as drawn. Not a new design: change only the critical places.",
        obj({{"title", str("a few words")}, {"reason", str("why it is better, one or two sentences")}, {"diff", str("KSL diff over the cards")}},
            {"title", "reason", "diff"})}},
      {"answer", {"Answer the question (at most 80 tokens of observed facts).",
                  obj({{"text", {{"type", "string"}, {"maxLength", 400}}}}, {"text"})}},
      {"read_file", {"Read a file of your block (impl/x.cpp) or a neighbor api (<block>:api/x.hpp).",
                     obj({{"path", str("relative path")},
                          {"name", str("only this function or class of it: step, Player::step")},
                          {"offset", {{"type", "integer"}, {"description", "first line, 1-based"}}},
                          {"limit", {{"type", "integer"}, {"description", "number of lines"}}}},
                         {"path"})}},
      {"list_dir", {"List a folder of your block or a neighbor api.", obj({{"path", str("relative path, default .")}})}},
      {"grep", {"Search a regular expression in the files you may read.",
                obj({{"pattern", str("ECMAScript regex")}, {"path", str("folder, default .")}}, {"pattern"})}},
      {"write_file", {"Create or replace a file inside the folders you may write.",
                      obj({{"path", str("relative to the block root, e.g. impl/ring.cpp")}, {"content", str("full text")}},
                          {"path", "content"})}},
      {"edit_file", {"Replace one exact, unique string in a file inside your block.",
                     obj({{"path", str("relative to block root, e.g. impl/ring.cpp")}, {"old", {{"type", "string"}}}, {"new", {{"type", "string"}}}},
                         {"path", "old", "new"})}},
      {"build", {"Configure and build the project; returns compressed compiler errors.", obj(json::object())}},
      {"test", {"Build and run the tests of your block; returns pass counts and failing cases.",
                obj({{"filter", str("optional test case name filter")}})}},
      {"run_tool", {"Run a project command the people responsible for this block pinned for you (see the pinned section); "
                    "it runs in the project folder, without secrets in its environment, for at most 2 minutes.",
                    obj({{"tool", str("the command as pinned, e.g. tools/gen_model.sh")},
                         {"args", {{"type", "array"}, {"items", {{"type", "string"}}}, {"maxItems", 20}}}},
                        {"tool"})}},
      {"write_card", {"Write the KSL card of a block (creates its folder).",
                      obj({{"block", str("block id")}, {"ksl", str("full @block record")}}, {"block", "ksl"})}},
      {"write_api", {"Write a C++ api/ header of a leaf (interfaces and plain types only).",
                     obj({{"block", str("leaf id")}, {"file", str("header name, e.g. ring.hpp")}, {"code", str("C++ code")}},
                         {"block", "file", "code"})}},
  };
  return d;
}

ToolOutcome ok(std::string s) { return {std::move(s), false, false}; }
ToolOutcome err(std::string s) { return {std::move(s), true, false}; }
ToolOutcome done(std::string s) { return {std::move(s), false, true}; }

ToolOutcome from(const kk::Result<std::string>& r) { return r ? ok(*r) : err(r.error().message); }

json parse_input(const ToolCall& c, bool& bad) {
  auto j = json::parse(c.input_json.empty() ? "{}" : c.input_json, nullptr, false);
  bad = j.is_discarded() || !j.is_object() || j.contains("_unparsed");
  return bad ? json::object() : j;
}

// Shared query tools of schema-level agents.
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

}  // namespace

Tool tool_def(std::string_view name) {
  std::string key(name);
  auto it = defs().find(key);
  if (it == defs().end()) return {key, "", "{}"};
  std::string public_name = key.starts_with("report_") ? "report" : key;
  return {public_name, it->second.first, it->second.second.dump()};
}

// --- schema tools -----------------------------------------------------------------------

SchemaToolHost::SchemaToolHost(index::Index& idx, Role role, std::string scope, SchemaCallbacks cb)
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
  return out;
}

// The `next` steps of a plan: known blocks inside the project, each once, none that answered in this
// run, at most 8. Empty when fine.
namespace {
std::string plan_error(index::Index& idx, const SchemaCallbacks& cb, const json& in, const std::string& first) {
  if (!in.contains("next") || in["next"].is_null()) return {};
  if (!in["next"].is_array()) return "next must be a list of {block, difficulty, why}";
  if (!cb.plans) return "next is for a feature planned by the orchestrator; dispatch one block";
  if (in["next"].size() > 8) return "at most 8 blocks in next; plan the rest after them";
  auto snap = idx.snapshot();
  std::set<std::string> seen;
  if (!first.empty()) seen.insert(first);
  for (const auto& step : in["next"]) {
    if (!step.is_object()) return "each step of next is {block, difficulty, why}";
    std::string b = core::json_text(step, "block");
    if (snap.block(b) == nullptr) return fmt::format("next: unknown block '{}'", b);
    if (!core::in_scope(cb.limit, b)) {
      return fmt::format("next: the human limited this ticket to {}; {} is outside", core::join(cb.limit, ", "), b);
    }
    if (cb.unfit) {
      if (auto why = cb.unfit(b); !why.empty()) return "next: " + why;
    }
    if (!seen.insert(b).second) return fmt::format("next: {} is planned twice", b);
    auto d = core::json_text(step, "difficulty");
    if (d != "S" && d != "M" && d != "L") return fmt::format("next: difficulty of {} must be S, M or L", b);
    if (cb.excluded) {
      if (auto why = cb.excluded(b); !why.empty()) return fmt::format("next: {} already answered in this run ({})", b, why);
    }
  }
  return {};
}
}  // namespace

ToolOutcome SchemaToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (auto q = query_tool(idx_, c.name, in, scope_)) return *q;
  if (c.name == "removal_impact" && role_ == Role::Orchestrator) {
    return from(index::Views(idx_).removal_impact(core::json_text(in, "target"), core::json_text(in, "kind"), cb_.analyzer));
  }
  if (c.name == "ksl_reference" && role_ == Role::Orchestrator) {
    return ok(std::string(templates::get("prompts/ksl_reference.txt").value_or("")) + "\n" +
              std::string(templates::get("prompts/ksl_change_example.txt").value_or("")));
  }
  if (c.name == "dispatch") {
    auto snap = idx_.snapshot();
    std::string b = core::json_text(in, "block");
    if (snap.block(b) == nullptr) return err(fmt::format("unknown block '{}'", b));
    std::string scope = scope_ == "root" ? "" : scope_;
    if (b == scope || !index::Snapshot::under(scope, b)) {
      return err(fmt::format("dispatch must name a block inside {}", scope.empty() ? "the project" : scope));
    }
    if (!core::in_scope(cb_.limit, b)) {
      return err(fmt::format("the human limited this ticket to {} (and the blocks inside): dispatch one of them, or escalate "
                             "when the request needs a block outside",
                             core::join(cb_.limit, ", ")));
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
    auto diff = core::json_text(in, "difficulty");
    if (diff != "S" && diff != "M" && diff != "L") return err("difficulty must be S, M or L");
    if (core::json_text(in, "why").size() > 200) return err("why must be at most 20 words");
    if (in.contains("new_facts") && in["new_facts"].is_array() && in["new_facts"].size() > 2) return err("at most 2 new facts");
    if (auto why = plan_error(idx_, cb_, in, b); !why.empty()) return err(why);
    return done("dispatched to " + b);
  }
  if (c.name == "ask" && cb_.ask) return ok(cb_.ask(core::json_text(in, "block"), core::json_text(in, "question")));
  if (c.name == "run_tests" && cb_.run_tests) return ok(cb_.run_tests(core::json_text(in, "block")));
  if (c.name == "propose_change" && role_ == Role::Orchestrator) {
    auto d = parse_diff(core::json_text(in, "diff"));
    if (!d) return err(d.error().message);
    if (d->empty()) return err("the diff is empty");
    // The same checks as a worker's proposal: a diff that changes no card or breaks the
    // schema is refused here, so the model corrects it now and not the human at approval.
    if (cb_.check_change) {
      if (auto why = cb_.check_change(core::json_text(in, "diff")); !why.empty()) return err("the change cannot be proposed: " + why);
    }
    if (auto why = plan_error(idx_, cb_, in, ""); !why.empty()) return err(why);
    return done("change proposed");
  }
  if (c.name == "close" && role_ == Role::Orchestrator) return done("closed");
  if (c.name == "escalate" && role_ == Role::Orchestrator) {
    if (core::trim(core::json_text(in, "note")).empty()) return err("say what the human must do in note");
    return done("given to the human");
  }
  if (c.name == "report" && role_ == Role::Navigator) {
    if (core::json_text(in, "status") != "not_here") return err("a navigator reports only status=not_here");
    return done("sent back up");
  }
  return err("unknown tool " + c.name);
}

// --- leaf tools ---------------------------------------------------------------------------

namespace {

// "no such file: x; impl/ has: a.cpp, b.cpp" — what is there instead, so the agent does not guess.
std::string missing(const Sandbox& sb, const fs::path& abs, const char* what, const std::string& asked) {
  std::string out = fmt::format("no such {}: {}", what, asked);
  std::error_code ec;
  for (auto dir = abs.parent_path(); !dir.empty() && dir != dir.parent_path(); dir = dir.parent_path()) {
    if (!sb.resolve_read(sb.display(dir)).has_value()) break;  // left the sandbox
    if (!fs::is_directory(dir, ec)) continue;
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      auto n = e.path().filename().string();
      if (n.starts_with(".")) continue;
      names.push_back(e.is_directory(ec) ? n + "/" : n);
    }
    std::sort(names.begin(), names.end());
    if (names.size() > 30) {
      auto more = names.size() - 30;
      names.resize(30);
      names.push_back(fmt::format("and {} more", more));
    }
    auto where = sb.display(dir);
    out += fmt::format("; {} has: {}", where == "." ? std::string("your folder") : where,
                       names.empty() ? std::string("nothing yet") : core::join(names, ", "));
    break;
  }
  return out;
}

// A failed build whose errors are all in files this agent may not change: say so, or it spends its
// steps on other blocks' errors (free-AI log: testers looping on stale impl/ of other leaves).
std::string build_hint(const Sandbox& sb, const std::string& summary) {
  bool mine = false;
  bool cmake = false;
  std::vector<std::string> elsewhere;
  for (const auto& line : core::split(summary, '\n')) {
    if (line.starts_with("CMake Error at CMakeLists.txt")) {
      cmake = true;
      continue;
    }
    auto colon = line.find(':');
    if (colon == std::string::npos || colon == 0) continue;
    std::string file = line.substr(0, colon);
    if (file.front() == '/' || !core::contains(file, "/")) continue;  // system headers, linker lines
    auto abs = core::normalize(sb.project() / file);
    if (sb.resolve_write(sb.display(abs)).has_value()) {
      mine = true;
      break;
    }
    if (std::find(elsewhere.begin(), elsewhere.end(), file) == elsewhere.end() && elsewhere.size() < 6) elsewhere.push_back(file);
  }
  if (mine) return "";
  std::string out;
  if (!elsewhere.empty()) {
    out += fmt::format("None of these errors is in a file you may change ({}). Do not fix or work around them: do your own part, "
                       "and if it cannot be checked, report it with these files named in cause.\n",
                       core::join(elsewhere, ", "));
  }
  if (cmake) {
    out += sb.imported() ? "CMakeLists.txt is the project's own build and not yours to edit; a new source file of your card is added "
                           "to it by Karkas when you report done.\n"
                         : "CMakeLists.txt is generated by Karkas from the schema; it is not yours to edit.\n";
  }
  return out;
}

// The compiler warnings in files this agent may change: a change must not add warnings, and the
// project's build shows only the files it compiled (ADR 0027).
std::string own_warnings(const Sandbox& sb, const std::string& warnings) {
  std::vector<std::string> mine;
  for (const auto& line : core::split(warnings, '\n')) {
    auto colon = line.find(':');
    if (colon == std::string::npos || colon == 0) continue;
    std::string file = line.substr(0, colon);
    if (file.front() == '/') continue;  // system headers
    auto abs = core::normalize(sb.project() / file);
    if (sb.resolve_write(sb.display(abs)).has_value()) mine.push_back(line);
  }
  if (mine.empty()) return "";
  return "warnings in your files (a change must not add warnings: fix the ones your change made):\n" + core::join(mine, "\n") + "\n";
}

}  // namespace

LeafToolHost::LeafToolHost(Sandbox sandbox, Role role, ITestService& tests, std::vector<std::string> test_labels)
    : sb_(std::move(sandbox)), role_(role), tests_(tests), labels_(std::move(test_labels)) {}

std::vector<Tool> LeafToolHost::tools() const {
  std::vector<Tool> out;
  for (const char* n : {"read_file", "list_dir", "grep", "write_file", "edit_file", "build", "test", "report_leaf"}) {
    out.push_back(tool_def(n));
  }
  if (!pinned_tools_.empty()) {
    auto t = tool_def("run_tool");
    t.description += " Pinned here: " + core::join(pinned_tools_, ", ") + ".";
    out.insert(out.end() - 1, t);  // before report_leaf
  }
  if (sb_.flat()) {  // outside C/C++ (docs/adr/0086)
    static const std::map<std::string, std::string> files = {
        {"read_file", "Read a file of your block (gallery.js) or of a linked one (<block>:gallery.js)."},
        {"list_dir", "List a folder of your block (.) or of a linked one (<block>:.)."},
        {"write_file", "Create or replace a file in the folder of your block."}};
    for (auto& t : out) {
      if (auto it = files.find(t.name); it != files.end()) t.description = it->second;
      t.schema_json = core::replace_all(t.schema_json, "impl/ring.cpp", "gallery.js or tests/unit/gallery.test.js");
    }
  }
  if (sb_.wide()) {  // the repair agent (docs/adr/0085)
    static const std::map<std::string, std::string> whole = {
        {"read_file", "Read a file of the project (blocks/<block>/impl/x.cpp, a card, an api header)."},
        {"list_dir", "List a folder of the project."},
        {"grep", "Search a regular expression in the files of the project or of one folder."},
        {"write_file", "Create or replace a file in api/, impl/ or tests/unit/ of a block."},
        {"edit_file", "Replace one exact, unique string in a file of api/, impl/ or tests/unit/ of a block."},
        {"build", "Build the whole project, going on after errors; returns every error by block."},
        {"test", "Build the whole project and run all tests; returns errors by block, pass counts and failing cases."}};
    for (auto& t : out) {
      if (auto it = whole.find(t.name); it != whole.end()) t.description = it->second;
      if (!sb_.flat()) continue;
      if (t.name == "read_file") t.description = "Read a file of the project (blocks/<block>/x.js, a card).";
      if (t.name == "write_file") t.description = "Create or replace a file in the folder of a block.";
      if (t.name == "edit_file") t.description = "Replace one exact, unique string in a file of a block.";
    }
  }
  return out;
}

ToolOutcome LeafToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (c.name == "run_tool") {  // docs/adr/0068
    const auto tool = core::json_text(in, "tool");
    if (std::find(pinned_tools_.begin(), pinned_tools_.end(), tool) == pinned_tools_.end()) {
      return err(pinned_tools_.empty() ? std::string("no tool is pinned for this block")
                                       : "only the pinned tools run here: " + core::join(pinned_tools_, ", "));
    }
    if (auto why = core::pin_tool_problem(tool_root_, tool); !why.empty()) return err(why);
    runner::RunOptions o;
    o.argv = {(tool_root_ / tool).string()};
    if (in.contains("args") && in["args"].is_array()) {
      for (const auto& a : in["args"]) {
        if (a.is_string()) o.argv.push_back(a.get<std::string>());
      }
    }
    o.cwd = tool_root_;
    o.timeout = std::chrono::minutes(2);  // the clean environment: no keys, tokens or passwords reach it
    o.max_output = 64u << 10;
    auto r = runner::run(o);
    if (!r) return err(r.error().message);
    return ok(fmt::format("exit {}{}\n{}", r->exit_code, r->timed_out ? " (stopped after 2 minutes)" : "", r->output));
  }
  if (c.name == "read_file") {
    auto p = sb_.resolve_read(core::json_text(in, "path"));
    if (!p) return err(p.error().message);
    if (fs::is_directory(*p)) return err("this is a folder; use list_dir");
    if (std::error_code ec; !fs::exists(*p, ec)) return err(missing(sb_, *p, "file", core::json_text(in, "path")));
    auto text = core::read_file(*p);
    if (!text) return err("cannot read " + core::json_text(in, "path"));
    reads_.push_back(sb_.display(*p));
    if (const auto name = core::json_text(in, "name"); !name.empty()) {
      std::string out;
      for (const auto& x : core::pieces_of(*text, *p, name)) out += fmt::format("lines {}-{}\n", x.from, x.to) + x.text;
      if (out.empty()) return err(fmt::format("no definition of {} in {}: grep finds where it is", name, core::json_text(in, "path")));
      return ok(out);
    }
    int offset = in.value("offset", 0);
    int limit = in.value("limit", 0);
    if (offset > 0 || limit > 0) {
      // Raw lines: core::split trims, and a model copies these lines into edit_file's `old`, which
      // must match the file with its indentation (flappy T-0014: a tester got its code unindented).
      std::vector<std::string> lines;
      for (std::size_t start = 0; start <= text->size();) {
        auto end = text->find('\n', start);
        if (end == std::string::npos) end = text->size();
        lines.push_back(text->substr(start, end - start));
        start = end + 1;
      }
      std::string out;
      int from_line = std::max(1, offset);
      int to_line = limit > 0 ? from_line + limit - 1 : static_cast<int>(lines.size());
      for (int i = from_line; i <= to_line && i <= static_cast<int>(lines.size()); ++i) out += lines[static_cast<std::size_t>(i - 1)] + "\n";
      return ok(out);
    }
    constexpr std::size_t kMax = 64 * 1024;
    if (text->size() > kMax) return ok(core::truncate_utf8(*text, kMax) + "\n... (truncated; use offset/limit)");
    return ok(*text);
  }
  if (c.name == "list_dir") {
    std::string path = core::json_text(in, "path");
    auto p = sb_.resolve_read(path.empty() ? "." : path);
    if (!p) return err(p.error().message);
    std::error_code ec;
    if (!fs::exists(*p, ec)) {
      // The own folder of an integration tester exists only after its first file.
      if (sb_.display(*p) == ".") return ok("(empty: nothing is written here yet)\n");
      return err(missing(sb_, *p, "folder", path));
    }
    if (!fs::is_directory(*p, ec)) return err(fmt::format("{} is a file, not a folder: use read_file", path));
    std::vector<std::string> entries;
    std::size_t hidden = 0;
    for (const auto& e : fs::directory_iterator(*p, ec)) {
      auto n = e.path().filename().string();
      if (n.starts_with(".")) continue;
      // Only what can be read is listed (an imported block's folder holds other blocks' files too).
      if (!sb_.resolve_read(sb_.display(e.path())).has_value()) {
        ++hidden;
        continue;
      }
      if (e.is_directory(ec)) {
        entries.push_back(n + "/");
      } else {
        entries.push_back(fmt::format("{} {}", n, e.file_size(ec)));
      }
    }
    std::sort(entries.begin(), entries.end());
    std::string out = entries.empty() ? "(empty)\n" : core::join(entries, "\n") + "\n";
    if (hidden > 0 && sb_.imported()) out += fmt::format("({} more entries belong to other blocks or are not readable)\n", hidden);
    return ok(out);
  }
  if (c.name == "grep") {
    constexpr std::size_t kMaxPatternBytes = 512;
    constexpr std::size_t kMaxRegexLineBytes = 4096;
    const std::string pat = core::json_text(in, "pattern");
    if (pat.size() > kMaxPatternBytes) return err("bad regex: pattern is too long (limit 512 bytes)");
    const bool literal = pat.find_first_of(".^$*+?()[]{}|\\") == std::string::npos;
    auto check_safe_regex = [](std::string_view p) -> std::string {
      struct Group {
        bool has_quant = false;
        bool has_alt = false;
      };
      std::vector<Group> stack;
      bool in_class = false;
      std::size_t class_start = 0;
      int quant_count = 0;
      for (std::size_t i = 0; i < p.size(); ++i) {
        char ch = p[i];
        if (in_class) {
          if (ch == '\\' && i + 1 < p.size()) {
            ++i;
            continue;
          }
          if (ch == ']' && !(i == class_start || (i == class_start + 1 && p[class_start] == '^'))) {
            in_class = false;
          }
          continue;
        }
        if (ch == '\\') {
          if (i + 1 < p.size() && p[i + 1] >= '1' && p[i + 1] <= '9') {
            return "backreferences are not allowed in grep (catastrophic backtracking risk)";
          }
          if (i + 1 < p.size()) ++i;
          continue;
        }
        if (ch == '[') {
          in_class = true;
          class_start = i + 1;
          continue;
        }
        if (ch == '(') {
          if (stack.size() >= 6) return "regex group nesting exceeds limit (6)";
          stack.push_back({});
          continue;
        }
        if (ch == '|') {
          if (!stack.empty()) stack.back().has_alt = true;
          continue;
        }
        if (ch == ')') {
          if (stack.empty()) break;
          Group g = stack.back();
          stack.pop_back();
          char next = (i + 1 < p.size()) ? p[i + 1] : '\0';
          if ((next == '*' || next == '+' || next == '{') && (g.has_quant || g.has_alt)) {
            return "nested quantifiers or repeated alternation are refused (ReDoS risk); simplify the pattern";
          }
          if (!stack.empty() && (g.has_quant || next == '*' || next == '+' || next == '?' || next == '{')) {
            stack.back().has_quant = true;
          }
          continue;
        }
        if (ch == '*' || ch == '+' || ch == '?' || ch == '{') {
          if (ch == '{') {
            auto close = p.find('}', i + 1);
            if (close != std::string_view::npos) {
              int cur_num = 0;
              for (std::size_t k = i + 1; k < close; ++k) {
                if (p[k] >= '0' && p[k] <= '9') {
                  cur_num = cur_num * 10 + (p[k] - '0');
                  if (cur_num > 256) return "regex quantifier bound exceeds 256";
                } else {
                  cur_num = 0;
                }
              }
              i = close;
            }
          }
          if (i + 1 < p.size() && p[i + 1] == '?') ++i;  // non-greedy suffix
          if (++quant_count > 16) return "too many quantifiers in regex (limit 16)";
          if (!stack.empty()) stack.back().has_quant = true;
        }
      }
      return {};
    };
    std::regex re;
    if (!literal) {
      if (auto unsafe = check_safe_regex(pat); !unsafe.empty()) return err("bad regex: " + unsafe);
      try {
        re = std::regex(pat);
      } catch (const std::regex_error& e) {
        return err(std::string("bad regex: ") + e.what());
      }
    }
    std::string path = core::json_text(in, "path");
    auto p = sb_.resolve_read(path.empty() ? "." : path);
    if (!p) return err(p.error().message);
    std::vector<std::string> hits;
    std::error_code ec;
    auto scan = [&](const fs::path& f) {
      if (!sb_.resolve_read(sb_.display(f))) return;
      std::error_code size_ec;
      if (fs::file_size(f, size_ec) > (4u << 20)) return;
      auto text = core::read_file(f);
      if (!text) return;
      if (text->find('\0') < 1024) return;  // binary (images, sounds)
      int n = 0;
      for (const auto& line : core::split(*text, '\n', false)) {
        ++n;
        if (hits.size() >= 100) return;
        bool matched = false;
        if (literal) {
          matched = line.find(pat) != std::string::npos;
        } else if (line.size() <= kMaxRegexLineBytes) {
          matched = std::regex_search(line, re);
        } else {
          auto slice = core::truncate_utf8(line, kMaxRegexLineBytes);
          matched = std::regex_search(slice, re);
        }
        if (matched) hits.push_back(fmt::format("{}:{}: {}", sb_.display(f), n, core::truncate_utf8(core::trim(line), 512)));
      }
      reads_.push_back(sb_.display(f));
    };
    if (fs::is_regular_file(*p, ec)) {
      scan(*p);
    } else if (auto listed = sb_.search_files(*p); !listed.empty()) {
      // An imported block from the project root: its files and the headers it may read.
      for (const auto& f : listed) scan(f);
    } else {
      for (auto it = fs::recursive_directory_iterator(*p, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it->is_directory(ec)) {
          // Folders the agent may not read are not walked (an imported project's build tree).
          if (!sb_.resolve_read(sb_.display(it->path())).has_value()) it.disable_recursion_pending();
          continue;
        }
        if (it->is_regular_file(ec)) scan(it->path());
      }
    }
    return ok(hits.empty() ? "(no matches)\n" : core::join(hits, "\n") + "\n");
  }
  if (c.name == "write_file" || c.name == "edit_file") {
    auto p = sb_.resolve_write(core::json_text(in, "path"));
    if (!p) return err(p.error().message);
    std::string content;
    if (c.name == "edit_file") {
      auto text = core::read_file(*p);
      if (!text) return err("cannot read " + core::json_text(in, "path"));
      std::string old = core::json_text(in, "old");
      if (old.empty()) return err("old must not be empty");
      std::size_t first = text->find(old);
      if (first == std::string::npos) return err("old text not found");
      if (text->find(old, first + 1) != std::string::npos) return err("old text is not unique; include more context");
      content = text->substr(0, first) + core::json_text(in, "new") + text->substr(first + old.size());
    } else {
      content = core::json_text(in, "content");
    }
    if (sb_.is_own_api(*p)) {
      if (sb_.api_access_of(*p) == ApiAccess::ValuesOnly) {
        auto before = core::read_file(*p).value_or("");
        if (!api_values_or_new_constants(before, content)) {
          return err("api/ is the frozen contract: only values of its constants may change and new constexpr constants be "
                     "added (a removed or changed declaration, a new type, field or function is a contract change: "
                     "report needs_contract_change with a KSL proposal)");
        }
      } else if (sb_.api_access_of(*p) == ApiAccess::Imported && !sb_.entry()) {
        // The public part of an imported header is what other blocks build on (ADR 0027); nothing builds
        // on the entry block, whose card may not list fn (E08): its public names are free (bugs.txt 28).
        std::string why;
        auto before = core::read_file(*p);
        if (before && !contract_kept(*p, *before, content, &why)) {
          const bool header = core::language_of(*p) != nullptr && core::language_of(*p)->id == "cpp";
          return err(fmt::format("{}: {}. The public part of this {} is the contract of {}: {} may "
                                 "change; a new or changed public function, type or field is a card change: report "
                                 "needs_contract_change with the card line (e.g. '~ @block {}' then '+ fn reset() -> void')",
                                 sb_.display(*p), why, header ? "header" : "file", sb_.block(),
                                 header ? "private members, inline bodies, initial values, comments, new #include lines and new public constants"
                                        : "private names, bodies, values, comments and imports",
                                 sb_.block()));
        }
      }
      api_written_ = true;
    }
    if (role_ == Role::Worker && sb_.flat() && !unmet_before_) unmet_before_ = unmet_names();
    if (auto r = core::write_file(*p, content); !r) return err(r.error().message);
    written_.insert(sb_.display(*p));
    return ok(fmt::format("wrote {} ({} bytes)", sb_.display(*p), content.size()));
  }
  if (c.name == "build" || c.name == "test") {
    if (prewrite_green_ && role_ == Role::Worker && written_.empty() && !approved_in_run_) {
      prewrite_green_ = false;
      return ok("unchanged: no files were written in this run yet (see 'last build/test' in your task). "
                "Write your changes before running build() or test(), or report status=needs_contract_change "
                "at once if the contract must change.\n");
    }
    if (sb_.wide()) {
      auto r = c.name == "build" ? tests_.build_and_test({}, true) : tests_.check_project();
      if (!r) return err(r.error().message);
      last_test_ = r->text;
      const auto now = core::load_schema(sb_.project());
      if (r->build_ok) return ok((c.name == "build" ? std::string("build ok\n") : r->text) + own_warnings(sb_, r->build_warnings));
      return ok("build failed\n" + (now && !r->errors.empty() ? errors_by_block(*now, *r) : r->build_summary + "\n"));
    }
    // build() of an imported block compiles the sources of its card (seconds); test() is the project's
    // full build and tests (minutes), which the ticket runs after its last block anyway (ADR 0028).
    std::vector<std::string> sources;
    if (c.name == "build" && sb_.imported()) {
      for (const auto& f : sb_.own_files()) {
        fs::path p(f);
        // C and C++ sources compile alone; other languages are checked by the project's own build and tests.
        if (core::language_of(p) != nullptr && core::language_of(p)->id == "cpp" && !core::is_interface_file(p)) sources.push_back(f);
      }
    }
    auto r = sources.empty() ? tests_.build_and_test(labels_, c.name == "build") : tests_.compile_check(sources);
    if (!r) return err(r.error().message);
    auto warn = own_warnings(sb_, r->build_warnings);
    if (c.name == "build") {
      return ok(r->build_ok ? (sources.empty() ? std::string("build ok\n") : r->text) + warn
                            : "build failed\n" + r->build_summary + "\n" + build_hint(sb_, r->build_summary));
    }
    last_test_ = r->text;
    if (!r->build_ok) return ok(r->text + build_hint(sb_, r->build_summary));
    if (r->text.starts_with("tests none found") && sb_.flat()) {
      return ok(r->text + warn + fmt::format("No test of {} exists yet: write it in tests/unit/ with the project's own test command in mind.\n", sb_.block()));
    }
    if (r->text.starts_with("tests none found")) {
      return ok(r->text + warn +
                fmt::format("No test of {} exists yet. Karkas compiles every tests/**/*.cpp of the block into one test "
                            "program (doctest: #include <doctest/doctest.h>, TEST_CASE, CHECK; no main(), no CMake "
                            "file) at the next build() or test(): write the test first.\n",
                            sb_.block()));
    }
    std::string hint;
    if (!r->ok && role_ == Role::Worker && sb_.imported()) {
      hint = "Note: project tests outside your block's files cannot be edited by a worker. If your change is right "
             "and a failing project test checks old behaviour that this task changes on purpose (or has a flaw), "
             "report status=needs_tester (or status=done when your change is complete) and name the failing test "
             "and why in cause.\n";
    }
    return ok(r->text + warn + hint);
  }
  if (c.name == "report") {
    std::string st = core::json_text(in, "status");
    static const std::vector<std::string> worker = {"fixed",      "done",     "failed",      "needs_contract_change",
                                                    "needs_info", "not_here", "needs_tester"};
    if (st.empty()) {
      return err(fmt::format("report needs status, one of: {}", core::join(worker, ", ")));
    }
    if (std::find(worker.begin(), worker.end(), st) == worker.end()) {
      return err(fmt::format("unknown status '{}'; use one of: {}", st, core::join(worker, ", ")));
    }
    if (role_ == Role::Tester && st != "done" && st != "failed") return err("a tester reports status done or failed");
    // Work left in other blocks keeps the ticket open (docs/adr/0086): it must name blocks that exist.
    if (in.contains("left") && !in["left"].is_null()) {
      if (!in["left"].is_array()) return err("left must be a list of {block, what}");
      auto schema = core::load_schema(sb_.project());
      for (const auto& l : in["left"]) {
        const auto b = l.is_object() ? core::json_text(l, "block") : std::string();
        if (b.empty() || core::json_text(l, "what").empty()) return err("each entry of left is {block, what}");
        const auto* known = schema ? schema->find(b) : nullptr;
        if (known != nullptr && known->kind == core::BlockKind::Group) {  // nobody writes a group: the ask would never be answered
          std::vector<std::string> leaves;
          for (const auto* x : schema->leaves_under(b)) leaves.push_back(x->id);
          return err(fmt::format("left: {} is a group; name a block inside it: {}", b, core::join(leaves, ", ")));
        }
        if (!schema || known != nullptr) continue;
        std::vector<std::string> ids;
        for (const auto& x : schema->blocks) ids.push_back(x.id);
        if (ids.size() > 60) ids.resize(60);
        return err(fmt::format("left: unknown block '{}'; the blocks: {}", b, core::join(ids, ", ")));
      }
    }
    // A proposal that cannot become a @change (a unified diff of api/, a '~ line' edit, a diff that
    // changes no card or breaks the schema) is refused here so the model fixes it in the same run.
    if (st == "needs_contract_change") {
      auto prop = normalize_block_proposal(core::json_text(in, "proposal"), sb_.block());
      if (!prop.empty()) {
        if (auto ok = check_proposal(sb_.project(), prop); !ok) {
          return err("proposal cannot become a @change (" + ok.error().message +
                     "). Card diff syntax: '~ @block <id>' selects the block, '+ <card line>' adds a line, "
                     "'- <card line>' removes one; to change a line send '- old line' then '+ new line' "
                     "('~' never goes before a card line). Or leave proposal empty and name the missing "
                     "declaration in cause and fix.");
        }
        // Auto: approved now, and the worker goes on with the new card in this same run (no round
        // through the orchestrator and a second whole run of this worker).
        if (approve_now_ && role_ == Role::Worker) {
          if (auto r = approve_now_(core::json_text(in, "cause"), prop)) {
            // The approved card may give the block new files or links: the sandbox follows it
            // (an imported block that took a data file writes it in this same run).
            if (auto schema = core::load_schema(sb_.project())) sb_ = sb_.renewed(*schema);
            sb_.set_api_access(ApiAccess::Full);
            approved_in_run_ = true;
            return ok(*r);
          }
        }
      }
    }
    if ((st == "done" || st == "fixed") && unmet_before_ && !names_told_) {
      auto unmet = unmet_names();
      std::erase_if(unmet, [&](const std::string& u) { return std::find(unmet_before_->begin(), unmet_before_->end(), u) != unmet_before_->end(); });
      if (!unmet.empty()) {
        names_told_ = true;
        return err("not reported yet. Your code reads names its data does not have:\n- " + core::join(unmet, "\n- ") +
                   "\nRead the files of the block that makes the data and use its names, without spare ones; a name it must add goes into left. "
                   "Then report again (as it is, when these names are right after all).");
      }
    }
    if ((st == "done" || st == "fixed") && std::exchange(whole_test_, false)) {
      const auto schema = core::load_schema(sb_.project());
      if (auto why = schema ? no_whole_test(*schema) : std::string(); !why.empty()) return err("not reported yet: " + why + " Run test(), then report again.");
    }
    return done("reported " + st);
  }
  return err("unknown tool " + c.name);
}

std::vector<std::string> LeafToolHost::unmet_names() const {
  std::vector<std::string> out;
  const auto schema = core::load_schema(sb_.project());
  if (!schema || !core::shapes_on_cards(schema->project)) return out;
  for (const auto& i : code::handed_key_issues(*schema, index::collect_code_files(*schema), sb_.block())) out.push_back(i.message);
  return out;
}

// --- architect tools ----------------------------------------------------------------------

ArchitectToolHost::ArchitectToolHost(fs::path root, index::Index& idx, std::string scope, std::set<std::string> frozen)
    : root_(std::move(root)), idx_(idx), scope_(std::move(scope)), frozen_(std::move(frozen)) {}

bool is_empty_group(const core::Issue& i) { return i.code == "E06" && core::contains(i.message, "no children"); }

bool ArchitectToolHost::may_write(const std::string& block) const {
  if (cards_) return core::in_scope(*cards_, block);
  if (scope_.empty()) return core::id_depth(block) == 1 || block.starts_with("shared.");
  return core::Schema::is_under(scope_, block);
}

std::vector<std::string> ArchitectToolHost::open_errors(const core::Schema& schema) const {
  std::vector<std::string> out;
  auto add = [&](const core::Issue& i) {
    if (i.severity == 'E' && (no_errors_ || !is_empty_group(i))) out.push_back(i.str());
  };
  const auto delta = core::compare_issues(before_.value_or(std::vector<core::Issue>{}), core::check_schema(schema));
  for (const auto& i : delta.added) add(i);
  for (const auto& i : delta.kept) {
    if (i.block.empty() ? scope_.empty() : may_write(i.block)) add(i);
  }
  return out;
}

std::vector<std::string> ArchitectToolHost::open_warnings(const core::Schema& schema) const {
  std::vector<std::string> out;
  for (const auto& i : core::compare_issues(before_.value_or(std::vector<core::Issue>{}), core::check_schema(schema)).added) {
    if (i.code == "W14" && may_write(i.block)) out.push_back(i.str());
  }
  return out;
}

std::vector<Tool> ArchitectToolHost::tools() const {
  std::vector<Tool> out;
  auto schema = core::load_schema(root_);
  const bool flat = schema && core::flat_blocks(schema->project);
  for (const char* n : {"view", "search", "write_card", "write_api", "propose_change", "report_architect"}) {
    if (flat && std::string_view(n) == "write_api") continue;  // a file is its own interface there (docs/adr/0086)
    out.push_back(tool_def(n));
  }
  if (sketch_) out.insert(out.end() - 1, tool_def("propose_alternative"));
  return out;
}

ToolOutcome ArchitectToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (c.name == "view" || c.name == "search") return *query_tool(idx_, c.name, in, scope_);
  auto schema = core::load_schema(root_);
  if (!schema) return err(schema.error().message);
  if (!before_) before_ = core::check_schema(*schema);
  if (c.name == "write_card") {
    std::string id = core::json_text(in, "block");
    if (!core::is_block_path(id)) return err(fmt::format("'{}' is not a block id", id));
    if (!may_write(id)) {
      return err(fmt::format("{} is outside your scope ({})", id, cards_ ? core::join(*cards_, ", ") : scope_.empty() ? "top level" : scope_));
    }
    auto parent = core::parent_id(id);
    if (!parent.empty() && schema->find(parent) == nullptr) return err(fmt::format("write the card of {} first", parent));
    auto b = core::parse_block_text(core::json_text(in, "ksl"), id + "/block.ksl");
    if (!b) return err(b.error().str());
    if (b->id != id) return err(fmt::format("the card says @block {}, expected {}", b->id, id));
    // The card's own errors (a line its kind does not allow, no purpose or kind, a port named twice) are refused now,
    // while the model can still fix them: Test_game's design ended with 6 E08 that blocked every ticket.
    core::Schema one;
    one.blocks.push_back(*b);
    std::vector<std::string> own;
    std::string hint;
    for (const auto& i : core::check_schema(one)) {
      if (i.severity == 'E' && (i.code == "E02" || i.code == "E07" || i.code == "E08")) own.push_back(i.code + " " + i.message);
      if (i.code == "W04") hint += "; better: " + i.message;
    }
    if (!own.empty()) {
      // The lines its kind takes, from the table the check uses.
      std::string takes;
      if (b->kind) {
        std::vector<std::string> names;
        for (const auto& d : core::directive_table()) {
          if (d.record != "block") continue;
          bool ok = d.kinds.empty();
          for (const auto& k : core::split(d.kinds, ',')) ok = ok || k == b->kind_name();
          if (ok) names.emplace_back(d.name);
        }
        takes = fmt::format(" {} {} block takes only: {}.", b->kind_name().starts_with('e') ? "An" : "A", b->kind_name(),
                            core::join(names, ", "));
      }
      return err("the card has errors, nothing written: " + core::join(own, "; ") + "." + takes +
                 " Fix the card and write it again (an entry's rules go to note).");
    }
    if (const auto* old = schema->find(id); cards_ && old != nullptr && frozen_.contains(id)) {
      auto ports = [](const core::Block& x) {
        std::set<std::string> out;
        for (const auto& p : x.ports) out.insert(std::string(core::to_string(p.dir)) + " " + p.signature());
        return out;
      };
      if (ports(*old) != ports(*b)) {
        return err(fmt::format("the api/ of {} is frozen: keep its fn, in and out lines, or change them with propose_change "
                               "('~ @block {}', then '+ fn ...' / '- fn ...')",
                               id, id));
      }
    }
    auto path = schema->block_dir(id) / "block.ksl";
    if (auto r = core::write_file(path, core::write_block(*b)); !r) return err(r.error().message);
    written_.push_back(core::rel_str(root_, path));
    (void)idx_.update();
    return ok("wrote " + core::rel_str(root_, path) + hint);
  }
  if (c.name == "write_api") {
    std::string id = core::json_text(in, "block");
    const auto* b = schema->find(id);
    if (b == nullptr) return err(fmt::format("write the card of {} first", id));
    if (!b->has_code()) return err(fmt::format("{} is a group: api/ belongs to leaves", id));
    if (!may_write(id)) return err(fmt::format("{} is outside your scope", id));
    if (frozen_.contains(id)) return err(fmt::format("api/ of {} is frozen; propose a change instead", id));
    std::string file = core::json_text(in, "file");
    fs::path fp(file);
    bool safe = !file.empty() && file.find('\\') == std::string::npos && file.find('\0') == std::string::npos &&
                fp.is_relative() && !fp.has_root_name() && !fp.has_root_directory() &&
                std::none_of(fp.begin(), fp.end(), [](const fs::path& p) { return p.empty() || p == "." || p == ".."; });
    auto ext = fp.extension().string();
    if (!safe || (ext != ".hpp" && ext != ".h")) return err("file must be a relative .hpp or .h name");
    const fs::path root_norm = core::normalize(root_);
    const fs::path block_dir = core::normalize(schema->block_dir(id));
    const fs::path api_dir = core::normalize(block_dir / schema->project.dirs.api);
    const fs::path lex_path = (api_dir / fp).lexically_normal();
    std::error_code ec;
    auto has_symlink_on_path = [&](const fs::path& base, const fs::path& full) {
      if (fs::is_symlink(base, ec)) return true;
      fs::path cur = base;
      for (const auto& part : full.lexically_relative(base)) {
        if (part.empty() || part == ".") continue;
        cur /= part;
        if (fs::is_symlink(cur, ec)) return true;
      }
      return false;
    };
    if (has_symlink_on_path(root_norm, lex_path)) return err("refusing to write api/ through a symlink");
    const fs::path path = core::normalize(lex_path);
    if (!core::is_within(root_norm, api_dir) || !core::is_within(api_dir, path) || path == api_dir) {
      return err("file resolves outside the block's api/ folder");
    }
    if (auto r = core::write_file(path, core::json_text(in, "code")); !r) return err(r.error().message);
    written_.push_back(core::rel_str(root_, path));
    return ok("wrote " + core::rel_str(root_, path));
  }
  if (c.name == "propose_change") {
    auto d = parse_diff(core::json_text(in, "diff"));
    if (!d) return err(d.error().message);
    if (cards_) {
      if (auto ok_diff = check_proposal(root_, core::json_text(in, "diff")); !ok_diff) return err("the change cannot be stored: " + ok_diff.error().message);
    }
    return done("change proposed; it waits for human approval");
  }
  if (c.name == "propose_alternative" && sketch_) {
    auto diff = core::json_text(in, "diff");
    if (auto ok_diff = check_proposal(root_, diff); !ok_diff) return err("the alternative cannot be stored: " + ok_diff.error().message);
    auto ch = propose_change(root_, "architect prototype", core::truncate_utf8(core::json_text(in, "title") + ": " + core::json_text(in, "reason"), 400), diff);
    if (!ch) return err("the alternative cannot be stored: " + ch.error().message);
    alternatives_.push_back(ch->id + " " + core::json_text(in, "title"));
    return ok(fmt::format("stored as {}: the human sees it on the schema and approves or rejects it", ch->id));
  }
  if (c.name == "report") {
    // An error left in the cards blocks every ticket (docs/adr/0086): corrected here, while the model still has them in
    // its context. A model that cannot is let go after three times; the human reads the errors in the result.
    if (core::json_text(in, "status") != "failed" && refused_ < 3) {
      if (auto errors = open_errors(*schema); !errors.empty()) {
        ++refused_;
        const auto more = errors.size() > 10 ? fmt::format("\n... and {} more", errors.size() - 10) : std::string();
        if (errors.size() > 10) errors.resize(10);
        return err("the cards have errors; correct them with write_card, then report:\n" + core::join(errors, "\n") + more);
      }
    }
    if (sketch_ && core::json_text(in, "status") == "done") {
      // The prototype is kept, or each place it is not is explained (docs/adr/0035): checked here,
      // so the model keeps it or explains it in this run.
      auto s = *sketch_;
      for (auto& [k, v] : parse_sketch_map(core::json_text(in, "map"))) s.map[k] = v;
      auto check = check_sketch(s, shape_of(*schema));
      auto open = unexplained_gaps(s, check, core::json_text(in, "deviations"));
      if (!open.empty()) {
        return err("the human's prototype is not kept: " + core::join(open, "; ") +
                   ". Keep it (the same ids; a renamed block goes into map as 'prototype_id -> block_id'; a dependency is a link "
                   "between the two blocks or blocks inside them), or say in deviations why, naming each.");
      }
      map_ = s.map;
      deviations_ = core::json_text(in, "deviations");
    }
    if (auto open = open_warnings(*schema); core::json_text(in, "status") == "done" && !warned_ && !open.empty()) {
      warned_ = true;
      if (open.size() > 12) open.resize(12);
      return err("the cards leave something open; correct it with write_card, then report (it is said once):\n" + core::join(open, "\n"));
    }
    return done("reported " + core::json_text(in, "status"));
  }
  return err("unknown tool " + c.name);
}

// --- ask tools ---------------------------------------------------------------------------------

AskToolHost::AskToolHost(index::Index& idx, const core::Schema& schema, std::string block) : idx_(idx), block_(std::move(block)) {
  const auto* b = schema.find(block_);
  leaf_ = b != nullptr && b->has_code();
  if (leaf_) sb_.emplace(schema, block_, Role::Worker);
}

std::vector<Tool> AskToolHost::tools() const {
  std::vector<Tool> out;
  if (leaf_) {
    for (const char* n : {"read_file", "list_dir", "grep"}) out.push_back(tool_def(n));
  } else {
    for (const char* n : {"view", "neighbors", "status", "probes"}) out.push_back(tool_def(n));
  }
  out.push_back(tool_def("answer"));
  return out;
}

ToolOutcome AskToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (c.name == "answer") return done("answered");
  if (!leaf_) {
    if (auto q = query_tool(idx_, c.name, in, block_)) return *q;
    return err("unknown tool " + c.name);
  }
  if (c.name == "read_file" || c.name == "list_dir" || c.name == "grep") {
    struct NoTests final : ITestService {
      kk::Result<TestRun> build_and_test(const std::vector<std::string>&, bool) override { return kk::fail("ask", "not available"); }
    } none;
    LeafToolHost h(*sb_, Role::Worker, none, {});
    return h.call(c);
  }
  return err("unknown tool " + c.name);
}

}  // namespace kk::agents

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
