#include "kk/agents/tool_defs.hpp"

#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"

namespace kk::agents {

using json = nlohmann::json;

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
      {"report_repair_tester",
       {"Finish: done = you could not break the repair, failed = you broke it and a test that fails shows it. The program runs the tests again.",
        obj({{"status", {{"type", "string"}, {"enum", {"done", "failed"}}}},
             {"cause", {{"type", "string"}, {"maxLength", 600}, {"description", "failed: what breaks, and with which input"}}},
             {"fix", {{"type", "string"},
                      {"maxLength", 600},
                      {"description", "done: what you tried (the kinds of input, the sizes, how many cases); failed: where in the code you think the cause is"}}},
             {"files", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "the tests you wrote"}}},
             {"left", {{"type", "array"},
                       {"maxItems", 6},
                       {"description", "another bug you met on the way, with another symptom and another cause: it gets a ticket of its own"},
                       {"items", obj({{"block", str("block id")}, {"what", {{"type", "string"}, {"maxLength", 300}}}}, {"block", "what"})}}}},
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
      {"test", {"Build, then run the tests of your block (all of the project where they cannot run alone); returns pass counts and failing cases.",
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

}  // namespace

Tool tool_def(std::string_view name) {
  std::string key(name);
  auto it = defs().find(key);
  if (it == defs().end()) return {key, "", "{}"};
  std::string public_name = key.starts_with("report_") ? "report" : key;
  return {public_name, it->second.first, it->second.second.dump()};
}

std::vector<Tool> in_own_folders(std::vector<Tool> tools, const project::Dirs& dirs) {
  auto in_json = dirs;  // the names as a string of JSON has them ("src\\parts")
  for (auto* name : {&in_json.blocks, &in_json.api, &in_json.impl, &in_json.tests, &in_json.mocks}) {
    const auto quoted = json(*name).dump(-1, ' ', false, json::error_handler_t::replace);
    *name = quoted.substr(1, quoted.size() - 2);
  }
  for (auto& t : tools) {
    if (t.name == "run_tool") continue;
    t.description = project::in_own_folders(t.description, dirs);
    t.schema_json = project::in_own_folders(t.schema_json, in_json);
  }
  return tools;
}

}  // namespace kk::agents
