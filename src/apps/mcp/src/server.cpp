#include "kk/mcp/server.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <nlohmann/json.hpp>
#include <thread>

#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/now.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/telling.hpp"
#include "short_change.hpp"

namespace kk::mcp {

using json = nlohmann::json;

namespace {

// JSON-RPC 2.0 error codes.
constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;

struct Tool {
  std::string name;
  std::string description;
  json schema;
};

json str_prop(const char* desc) { return json{{"type", "string"}, {"description", desc}}; }
// The agent the user named for a request (docs/adr/0072).
json agent_prop() {
  return json{{"type", "string"},
              {"enum", {"worker", "tester", "architect"}},
              {"description", "only when the user named one: the orchestrator picks the block, this agent takes the request there"}};
}

std::string template_text(std::string_view path) { return std::string(base::templates::get(path).value_or("")); }

std::vector<Tool> make_tools(const ServerOptions& o) {
  json block = str_prop("block id, e.g. stream.ring");
  json none = {{"type", "object"}, {"properties", json::object()}};
  std::vector<Tool> t = {
      {"kk_guide", "The full Karkas method (order of work, schema changes, delegation). Read it once before a feature or a "
                   "schema change; a bug or a small fix needs only kk_locate.",
       none},
      {"kk_ksl_reference", "Syntax of cards (block.ksl), links and change diffs, with examples.", none},
      {"kk_now",
       "Where the work stands (at most 3 KB): goal, state, tickets, decisions, what was tried, the next step, the blocks. Call it "
       "first in a new chat. While you work, add what only you know as it happens, one line each; the answer is then only 'noted'.",
       {{"type", "object"},
        {"properties",
         {{"decided", str_prop("a decision of the user that holds from now on")},
          {"tried", str_prop("a way that failed, and why, so that nobody tries it again")},
          {"next", str_prop("the next step, with file:line; replaces the one before")},
          {"done", str_prop("the task that is finished now; clears tried and next")}}}}},
      {"kk_overview", "Project overview (L0 view): top-level blocks with status and lifted links. Start here.",
       {{"type", "object"},
        {"properties", {{"use", {{"type", "boolean"}, {"description", "include shared blocks and use links"}}}}}}},
      {"kk_view", "View of one block: L1 for a group (children, internal/external links, probes), L2 for a leaf (card + neighbor ports).",
       {{"type", "object"},
        {"properties",
         {{"block", block},
          {"level", {{"type", "integer"}, {"enum", {1, 2}}, {"description", "1 group view, 2 leaf view; default by kind"}}},
          {"use", {{"type", "boolean"}}}}},
        {"required", {"block"}}}},
      {"kk_children", "Children of a block (or of the project) with kind, purpose, thread and status.",
       {{"type", "object"}, {"properties", {{"block", str_prop("block id; empty = top level")}}}}},
      {"kk_neighbors", "Links crossing the boundary of a block.",
       {{"type", "object"},
        {"properties",
         {{"block", block},
          {"kind", {{"type", "string"}, {"enum", {"data", "event", "call", "state", "use"}}}},
          {"dir", {{"type", "string"}, {"enum", {"in", "out", "both"}}}}}},
        {"required", {"block"}}}},
      {"kk_dependents", "Blocks that depend on the interface of a block (who breaks if it changes), also those that read its data without a link (handed).",
       {{"type", "object"}, {"properties", {{"block", block}}}, {"required", {"block"}}}},
      {"kk_path", "Chain of links from one block to another.",
       {{"type", "object"},
        {"properties", {{"from", str_prop("start block")}, {"to", str_prop("end block")}}},
        {"required", {"from", "to"}}}},
      {"kk_removal_impact",
       "What breaks if a block (with everything inside it) or the links a->b are removed: a dry run of the checks without "
       "it — the links cut, the code outside that still uses it, the new KSL/drift issues — and the change diff that "
       "removes it. Nothing is changed. Call it before you propose a change that removes a block or a link.",
       {{"type", "object"},
        {"properties",
         {{"target", str_prop("block id, or a link 'a->b' (the links from a's subtree to b's)")},
          {"kind", {{"type", "string"}, {"enum", {"data", "event", "call", "state", "use"}}, {"description", "a link: only this kind"}}}}},
        {"required", {"target"}}}},
      {"kk_locate",
       "Where is it? Give the words of a symptom or a feature (\"ball passes through the net top\"): the blocks that "
       "probably hold it, ranked, with their files and the matching functions at file:line. Start a bug or a small change "
       "here instead of walking the levels.",
       {{"type", "object"}, {"properties", {{"text", str_prop("words of the symptom or the feature")}}}, {"required", {"text"}}}},
      {"kk_search", "Full-text search over block purposes, invariants and history.",
       {{"type", "object"}, {"properties", {{"text", str_prop("words to search")}}}, {"required", {"text"}}}},
      {"kk_history", "Recent bug/fix history of a block (and its descendants).",
       {{"type", "object"},
        {"properties", {{"block", block}, {"n", {{"type", "integer"}, {"minimum", 1}, {"maximum", 50}}}}},
        {"required", {"block"}}}},
      {"kk_code",
       "The code of one function or class (file:lines and text) instead of a whole file. Without a name: what the block defines, by file.",
       {{"type", "object"},
        {"properties",
         {{"block", str_prop("block id, with what is inside it; empty = the whole project")},
          {"name", str_prop("the function or class: step, Player::step")}}}}},
      {"kk_status", "Statuses, failing tests and drift; whole project when block is empty.",
       {{"type", "object"}, {"properties", {{"block", str_prop("block id; empty = project")}}}}},
      {"kk_probes", "Probe summaries (numbers, not logs) for a block or a link 'a->b'.",
       {{"type", "object"}, {"properties", {{"target", str_prop("block id or link a->b; empty = all")}}}}},
      {"kk_drift", "Schema/code drift report (KSL errors and D01-D13).",
       {{"type", "object"}, {"properties", {{"block", str_prop("block id; empty = project")}}}}},
      {"kk_note_bug",
       "Record a bug you noticed that is not your task — do not fix it. It becomes an open ticket for the user (karkas ticket "
       "list); name it in your report and go on with your own task. What is left of the bug you repair (the same symptom, or the "
       "same cause by another way) is no other bug: repair it too, or give it back to its ticket. If the block already has an open "
       "bug ticket, or the text names one, it answers with that ticket instead of creating another.",
       {{"type", "object"},
        {"properties",
         {{"summary", str_prop("one line: what is wrong, as a user would see it or as the code shows it")},
          {"where", str_prop("block, or file:line")},
          {"evidence", str_prop("why you think so: the line of code, a value, a test")},
          {"distinct", {{"type", "boolean"},
                        {"description", "true: another bug than the one of the ticket it answered with (another symptom, another cause)"}}}}},
        {"required", {"summary"}}}},
      {"kk_ticket_view", "A ticket. With 'at' it returns the path view an agent at that block would get.",
       {{"type", "object"},
        {"properties", {{"id", str_prop("ticket id, e.g. T-0042")}, {"at", str_prop("block id or root for the path view")}}},
        {"required", {"id"}}}},
      {"kk_ticket_append", "Append one line to the trail of a ticket (tickets are append-only).",
       {{"type", "object"},
        {"properties",
         {{"id", str_prop("ticket id")},
          {"line", str_prop("KSL trail line, e.g. 'fact probe x min=0' or 'L1 navigator at=stream pick=stream.ring why=\"...\"'")}}},
        {"required", {"id", "line"}}}},
  };
  if (o.check) {
    t.push_back({"kk_check", "Check the schema and the code against it now: KSL errors/warnings (E, W) and drift (D01-D13).", none});
  }
  if (o.done) {
    t.push_back({"kk_done",
                 "Is the work done? Karkas looks for itself: the cards against the code, the build, the tests, whether the program starts and shows "
                 "something. Call it before you tell the user that something is done; it names what is missing, and what was wrong before your task "
                 "holds nobody. With ask it checks nothing: it notes that you stop with a question.",
                 {{"type", "object"},
                  {"properties",
                   {{"summary", str_prop("one line: what was done; the next chat reads it")},
                    {"ask", str_prop("the question that only the user can decide, or what you tried when the same thing failed three times")}}}}});
  }
  if (o.propose_change) {
    t.push_back({"kk_propose_change",
                 "Propose a schema change (new blocks, links, ports, functions, inv lines) as a KSL diff. It is checked first; "
                 "if it passes it is applied at once ('applied C-NNNN': go on) or stored for the user to approve ('proposed C-NNNN': wait), "
                 "as the project is set. Returns the cards with their size, or the problems to fix.",
                 {{"type", "object"},
                  {"properties",
                   {{"reason", str_prop("one line: why the schema changes")},
                    {"diff", str_prop("lines: '+ @block <id>' starts a new card from the following '+' lines; '~ @block <id>' "
                                      "selects a card, then '+ <ksl line>' adds and '- <ksl line>' removes a line")},
                    {"lang", str_prop("only while project.ksl says `lang auto`: the languages of the project, 'python', 'javascript html css'")}}},
                  {"required", {"reason", "diff"}}}});
  }
  if (o.cut) {
    t.push_back({"kk_cut",
                 "This project has code nobody has cut into blocks yet (box open). Before you change what a part of it does, or add to it, cut that part out: it becomes a "
                 "block of its own, its files stay where they are. The answer names what crosses its border: who calls it, what it calls, what both sides share. "
                 "A repair of a few lines that changes nothing for others needs no cut.",
                 {{"type", "object"},
                  {"properties",
                   {{"what", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "files, folders or functions; a function stands for its file, a header comes with its source"}}},
                    {"id", str_prop("name of the block; empty = by the first file")},
                    {"purpose", str_prop("one line: what it is for; empty = its first comment")}}},
                  {"required", {"what"}}}});
  }
  if (o.changes) {
    t.push_back({"kk_changes", "Schema changes: all of them with status (no id), or one with the card diff it makes.",
                 {{"type", "object"}, {"properties", {{"id", str_prop("change id, e.g. C-0003; empty = list")}}}}});
  }
  if (o.model_for) {
    t.push_back({"kk_model_for",
                 "Which model works on a block, as set in karkas.toml ([blocks], [levels], [roles], routing by size), and "
                 "(when using Claude Code) the subagent to delegate that work to. Call it before you implement, test or design a block.",
                 {{"type", "object"},
                  {"properties",
                   {{"block", str_prop("block id; empty = the project")},
                    {"role", {{"type", "string"},
                              {"enum", {"worker", "tester", "integration_tester", "architect", "orchestrator", "navigator",
                                        "composer", "ask", "designer"}},
                              {"description", "default: worker for a leaf, architect for a group or the project"}}}}}}});
  }
  if (o.brief) {
    t.push_back({"kk_brief",
                 "The order for a subagent: who it is (role), everything Karkas knows about the block (card, files, guarantees, the api it "
                 "may use, rules, how to test, what not to touch) and [fill] lines for the task, the spec with concrete numbers and the "
                 "checks. Fill them, add what you found, then hand it to a subagent of yours. Without arguments: the roles there are, also "
                 "those of this project, and how to write one of your own.",
                 {{"type", "object"},
                  {"properties",
                   {{"role", str_prop("architect | worker | tester | checker (tries to break what others wrote) | finder (the cause of a bug) | designer | a role "
                                      "of the project")},
                    {"block", str_prop("the block it works on; architect, finder and designer: also a group, or empty for the whole project")},
                    {"task", str_prop("the task, as a start")}}}}});
  }
  if (o.ready) {
    t.push_back({"kk_ready",
                 "The graph of tickets: the tickets ready to run (all they need is closed), which of them can run at the same "
                 "time (no shared block), who waits for whom, and the longest chain. Start ready ones with kk_ticket_run.",
                 {{"type", "object"}, {"properties", json::object()}}});
  }
  if (o.pins) {
    t.push_back({"kk_pins",
                 "The pinned instructions of a block (and the nested ones of the groups above it): standing orders of the "
                 "people responsible for it that anyone working there follows. Read-only: people set pins; propose one in "
                 "your report if you think it is needed.",
                 {{"type", "object"}, {"properties", {{"block", str_prop("block id; empty = the project")}}}}});
  }
  if (o.review) {
    t.push_back({"kk_review",
                 "Before accepting a subagent's work on a block: its guarantees as a checklist, the changed files (outside the "
                 "block flagged), the diff of its files, its issues and test status.",
                 {{"type", "object"}, {"properties", {{"block", str_prop("block whose work you review")}}}, {"required", {"block"}}}});
  }
  if (o.spec_search) {
    t.push_back({"kk_spec_search",
                 "Where is it, by what the code guarantees: the parts of the blocks whose formulas answer a task, ranked, without "
                 "reading code. State the task as claims made of the words of kk_spec_card(what=\"words\").",
                 {{"type", "object"},
                  {"properties",
                   {{"task", str_prop("what has to hold: \"repair: decodes(block) @multithread; reports(error, user)\"; add | change | repair, conditions after @")},
                    {"top", {{"type", "integer"}, {"description", "rows, default 12"}}},
                    {"why", str_prop("block:part or a block: why it is found or not, claim by claim, instead of the rows")}}},
                  {"required", {"task"}}}});
  }
  if (o.spec_card) {
    t.push_back({"kk_spec_card",
                 "What a part, a block, a group or the project guarantees and relies on, and who meets its needs. A guarantee "
                 "(block:part.G1): who relies on it, ask before you change it. \"words\": the predicates and the dictionary; \"state\": which "
                 "formulas are missing or behind their code.",
                 {{"type", "object"}, {"properties", {{"what", str_prop("block:part, block:part.G1, a block id, words, state; empty = the project")}}}}});
  }
  if (o.spec_slice) {
    t.push_back({"kk_spec_slice",
                 "What you need to work on one part: its code whole, and of the parts around it their guarantees and signatures. Read this "
                 "instead of files.",
                 {{"type", "object"},
                  {"properties",
                   {{"part", str_prop("block:part; the block alone when it is one part")},
                    {"budget", {{"type", "integer"}, {"description", "tokens; the neighbours tied least are left out first; default: all"}}}}},
                  {"required", {"part"}}}});
  }
  if (o.spec_mark) {
    t.push_back({"kk_spec_mark",
                 "After you changed the code of a part: say whether its formula still holds. Only what kk_spec_card marks as changed has to be "
                 "spoken of. Wrong lines are refused with the reason.",
                 {{"type", "object"},
                  {"properties",
                   {{"part", str_prop("block:part")},
                    {"formula",
                     {{"type", "object"},
                      {"description",
                       "{\"whole\": false, \"holds\": [\"G1\"], \"gives\": [{\"id\": \"G2\", \"claim\": \"builds(table) @multi_block\", \"evidence\": [\"function\"]}], "
                       "\"needs\": [{\"claim\": \"...\"}], \"gone\": [\"G3\"], \"words\": [{\"name\", \"kind\": \"type|cond\", \"is\", \"text\"}]}; no id: a new line; whole = true (the "
                       "default): these are all its lines"}}}}},
                  {"required", {"part", "formula"}}}});
  }
  if (o.shop) {
    const json names = {{"type", "array"}, {"items", {{"type", "string"}}}};
    const auto list = [&](const char* text) {
      json j = names;
      j["description"] = text;
      return j;
    };
    t.push_back({"kk_shop",
                 "Ready blocks with tested code (cache, login, job queue, undo, ...), the library of the internet where the user is signed in to it: "
                 "look here before you design a block of your own. Nothing: the list. words, functions, gives: those that do this, each line answered. take: proposes the change that brings them; their code comes "
                 "when the user approves it.",
                 {{"type", "object"},
                  {"properties",
                   {{"words", str_prop("what the block must do, in any words")},
                    {"functions", list("functions it must have: \"put(key, value)\"")},
                    {"gives", list("what it must guarantee, in plain words: \"a job is not lost by a restart\"")},
                    {"topic", str_prop("only of this topic: app | data | game | reliability | web | work | kit")},
                    {"node", str_prop("all of one: its functions, guarantees, variants of its code")},
                    {"about", str_prop("how one is used: its description, modes, settings, what it does not do; with language the example in it")},
                    {"needs", list("guarantees you want, as claims: \"keeps(session)\", or \"passwords.G1\"; the smallest choices that give them")},
                    {"take", list("nodes to bring into the project; with language or base another variant of one that is there")},
                    {"renew", list("blocks of the project to bring to the newest version of the library, [\"all\"] for every one; code that was changed here stays")},
                    {"join", list("two: what gives and what takes (\"camera_2d.update\", \"map.show.place\") or two common types: which ready block turns one into the other; [\"types\"]: the types with a written meaning")},
                    {"into", str_prop("take: a group of the project; empty = the top level")},
                    {"users", list("take: the blocks that call them, they get the links")},
                    {"language", str_prop("cpp | python | javascript: only with code in it; take: which one, where the project has several or `lang auto`")},
                    {"base", list("what the code stands on, sqlite or argon2: only with such code; take: that one, where a node has it (node=... says so)")}}}}});
  }
  if (o.run_tests) {
    t.push_back({"kk_run_tests", "Build and run the tests of a block subtree (no model involved); returns a compact summary; failures that "
                 "already have an open bug ticket are listed as known. With a block that the project's own CMakeLists.txt does not compile yet: "
                 "writes it into the target of its callers, and says so.",
                 {{"type", "object"}, {"properties", {{"block", str_prop("block id; empty = all")}}}}});
  }
  // The program's own agents (ADR 0024): the same protocol as `karkas task`; in mode "mcp" this
  // client is their model.
  if (o.start_ticket) {
    t.push_back({"kk_task",
                 "Give a feature or change to Karkas's agents, exactly like `karkas task`: a ticket is created and the "
                 "orchestrator, the navigators, a worker and a tester take it down the schema to the block. In mode mcp you are "
                 "their model: serve their turns with kk_agent_next / kk_agent_act until the ticket ends.",
                 {{"type", "object"},
                  {"properties",
                   {{"text", str_prop("what to do, in the user's words")},
                    {"block", str_prop("only inside this block and its subtree (the user chose it): the descent starts there; "
                                       "several blocks: a comma list; empty = the whole project, the orchestrator decides")},
                    {"agent", agent_prop()}}},
                  {"required", {"text"}}}});
    t.push_back({"kk_debug",
                 "Give a bug to Karkas's agents, exactly like `karkas debug`: a bug ticket goes down the schema to the block "
                 "with the cause; its worker adds a test that reproduces it and fixes it, and another agent tries to break the repair "
                 "before the ticket closes. In mode mcp serve the turns.",
                 {{"type", "object"},
                  {"properties",
                   {{"text", str_prop("the symptom")},
                    {"facts", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "facts you already have"}}},
                    {"block", str_prop("only inside this block and its subtree, or a comma list (the user chose it); empty = the whole project")},
                    {"agent", agent_prop()}}},
                  {"required", {"text"}}}});
  }
  if (o.run_ticket) {
    t.push_back({"kk_ticket_run",
                 "Run a ticket again or continue it (like `karkas ticket run`), with the same agents. With note: the user's "
                 "message about this ticket becomes its fact \"human: ...\" and the ticket runs (also a closed one).",
                 {{"type", "object"},
                  {"properties",
                   {{"id", str_prop("ticket id, e.g. T-0012")},
                    {"note", str_prop("the user's message about the ticket (what to add or correct)")},
                    {"agent", agent_prop()},
                    {"force", {{"type", "boolean"}, {"description", "run even if nothing changed since its last result"}}}}},
                  {"required", {"id"}}}});
  }
  if (o.prototype) {
    json port = {{"type", "object"},
                 {"properties",
                  {{"dir", {{"type", "string"}, {"enum", {"fn", "in", "out"}}}},
                   {"name", str_prop("identifier: a-z, 0-9, _")},
                   {"type", str_prop("optional: '(dt: float) -> void' of a fn, the type of data of in / out")}}},
                 {"required", {"dir", "name"}}};
    json sketch_block = {{"type", "object"},
                  {"properties",
                   {{"name", str_prop("identifier: a-z, 0-9, _")},
                    {"purpose", str_prop("optional, the user's words")},
                    {"kind", str_prop("optional: group | leaf | entry | shared (else the architect decides)")},
                    {"ports",
                     {{"type", "array"}, {"items", port}, {"description", "optional: functions and ports the user wants the block to have"}}}}},
                  {"required", {"name"}}};
    json dep = {{"type", "object"},
                {"properties",
                 {{"from", str_prop("block id")},
                  {"to", str_prop("block id")},
                  {"note", str_prop("optional")},
                  {"from_port", str_prop("optional: the port it leaves, 'out level'")},
                  {"to_port", str_prop("optional: the function or port it reaches, 'fn update', 'in frames'")}}},
                {"required", {"from", "to"}}};
    t.push_back({"kk_prototype",
                 std::string("The user's prototype: rough blocks and dependencies of a level that ") + (o.sends_prototype ? "the architect builds" : "you build") +
                     " the schema from, keeping its main logic (karkas-gui draws it as ghosts). view: the sketch and what the schema keeps of it. "
                     "set: write a sketch from the user's description (replaces the one there; the user sees and edits it in "
                     "karkas-gui)." + (o.sends_prototype ? " send: give it to the architect now — only when the user asked for it; in mode mcp serve the turns." : ""),
                 {{"type", "object"},
                  {"properties",
                   {{"action", {{"type", "string"}, {"enum", o.sends_prototype ? json{"view", "set", "send"} : json{"view", "set"}}}},
                    {"level", str_prop("set: the group it is drawn in; empty = the top level")},
                    {"idea", str_prop("set: what the project (or the group) does, in the user's words")},
                    {"blocks", {{"type", "array"}, {"items", sketch_block}}},
                    {"dependencies", {{"type", "array"}, {"items", dep}, {"description", "from uses / sends to / calls to"}}}}},
                  {"required", {"action"}}}});
  }
  if (o.implement) {
    t.push_back({"kk_implement",
                 "Implement the leaves and then the composition root, like `karkas implement <target>`, started in the "
                 "background: testers write the contract tests, workers the code. In mode mcp serve their turns.",
                 {{"type", "object"},
                  {"properties", {{"target", str_prop("block id, or \"all\" (default)")}}}}});
  }
  if (o.agent_next) {
    t.push_back({"kk_agent_next",
                 "The turns Karkas's agents wait for (mode mcp: you are their model). With list=true: who waits — ticket, role, "
                 "block, tier and the subagent of that tier — nothing is taken. Otherwise the oldest waiting turn (of `run` when "
                 "given) is taken and shown whole: the agent's system prompt, its tools and its messages — or, with `after` = "
                 "the turn of that run you answered last, only what is new since your answer. Answer it with kk_agent_act.",
                 {{"type", "object"},
                  {"properties",
                   {{"run", str_prop("serve this run only (its id from the list)")},
                    {"after", str_prop("with run: the turn of this run you answered last; you get only what is new since then")},
                    {"seen", {{"type", "array"}, {"items", {{"type", "string"}}},
                              {"description", "runs you served already in this session: a new run of the same role comes without "
                                              "the system prompt, tools and unchanged context you have"}}},
                    {"list", {{"type", "boolean"}, {"description", "only list what waits"}}},
                    {"wait_s", {{"type", "integer"}, {"description", "wait up to this many seconds for a turn (default 20, max 300)"}}}}}}});
  }
  if (o.agent_act) {
    t.push_back({"kk_agent_act",
                 "Your answer to one turn of an agent: calls of the agent's own tools (Karkas runs them in its sandbox) and "
                 "optional text. Returns the next turn of the same run (the results of your calls) or how the run ended.",
                 {{"type", "object"},
                  {"properties",
                   {{"turn", str_prop("the turn id from kk_agent_next")},
                    {"calls",
                     {{"type", "array"},
                      {"items",
                       {{"type", "object"},
                        {"properties", {{"name", {{"type", "string"}}}, {"input", {{"type", "object"}}}}},
                        {"required", {"name"}}}},
                      {"description", "tool calls of the agent, in order: [{\"name\": \"read_file\", \"input\": {\"path\": \"...\"}}]"}}},
                    {"text", str_prop("optional: your thoughts, as the model's text")},
                    {"wait_s", {{"type", "integer"}, {"description", "wait up to this many seconds for the next turn (default 60, max 300)"}}}}},
                  {"required", {"turn"}}}});
  }
  if (o.only_agent_tools) {
    std::erase_if(t, [](const Tool& x) { return x.name != "kk_agent_next" && x.name != "kk_agent_act"; });
  }
  if (!o.only_tools.empty()) std::erase_if(t, [&](const Tool& x) { return std::ranges::find(o.only_tools, x.name) == o.only_tools.end(); });
  return t;
}

// A file in other letters than UTF-8 may lie in any answer: what nobody can read is shown as such, the rest arrives.
std::string sent(const json& message) { return message.dump(-1, ' ', false, json::error_handler_t::replace); }

std::string response(const json& id, const json& result) { return sent(json{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}); }

std::string error(const json& id, int code, const std::string& message) {
  return sent(json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}});
}

json text_result(const std::string& text, bool is_error) {
  return json{{"content", json::array({json{{"type", "text"}, {"text", text}}})}, {"isError", is_error}};
}

// The answer of kk_agent_next / kk_agent_act: its text, and the pictures it names from .karkas/design/ of the project as
// images (the designer's screenshots, docs/adr/0093).
json turn_result(const std::string& text, bool is_error, const std::filesystem::path& project) {
  json r = text_result(text, is_error);
  for (const auto& p : base::design_images(text, project)) {
    auto bytes = base::read_file(p);
    if (!bytes) continue;
    const auto ext = base::to_lower(p.extension().string());
    r["content"].push_back({{"type", "image"}, {"data", base::base64(*bytes)}, {"mimeType", ext == ".png" ? "image/png" : "image/jpeg"}});
  }
  return r;
}

// Strict JSON check: only direct tools/call requests for kk_agent_next / kk_agent_act run
// asynchronously; arbitrary messages mentioning those names in string arguments stay serialized.
bool is_async_agent_call(std::string_view line) {
  auto msg = json::parse(line, nullptr, false);
  if (!msg.is_object() || msg.value("jsonrpc", "") != "2.0" || msg.value("method", "") != "tools/call") return false;
  auto it = msg.find("params");
  if (it == msg.end() || !it->is_object()) return false;
  std::string name = it->value("name", "");
  return name == "kk_agent_next" || name == "kk_agent_act";
}

// The answer to "initialize": the protocol version asked for when it is known, the server and how to use it.
json initialize_result(const ServerOptions& o, const json& params) {
  if (o.on_initialize) {
    std::string client_name;
    if (auto ci = params.find("clientInfo"); ci != params.end() && ci->is_object()) {
      if (auto n = ci->find("name"); n != ci->end() && n->is_string()) client_name = n->get<std::string>();
    }
    o.on_initialize(client_name);
  }
  std::string requested = params.value("protocolVersion", "");
  const auto& sv = Server::supported_versions();
  std::string version = std::find(sv.begin(), sv.end(), requested) != sv.end() ? requested : sv.front();
  return {{"protocolVersion", version},
          {"capabilities", {{"tools", {{"listChanged", false}}}}},
          {"serverInfo", {{"name", "karkas"}, {"version", o.version}}},
          {"instructions", o.instructions ? o.instructions() : std::string(base::trim(template_text("prompts/mcp_instructions.txt")))}};
}

// One call of a tool: its id, name and arguments; the answers are JSON-RPC responses.
struct Call {
  const json& id;
  const std::string& name;
  const json& args;

  [[nodiscard]] std::string text(const std::string& t, bool is_error = false) const { return response(id, text_result(t, is_error)); }
  [[nodiscard]] std::string of(const Result<std::string>& r) const { return r ? text(*r) : text(r.error().message, true); }
  [[nodiscard]] std::string arg(const char* key) const { return base::json_text(args, key); }
  // A number, also written as text ("3", "L2", "2000 tokens") as models do; what has none counts as not given.
  [[nodiscard]] int number(const char* key, int otherwise) const {
    const auto v = arg(key);
    auto from = v.find_first_of("0123456789");
    if (from == std::string::npos) return otherwise;
    if (from > 0 && v[from - 1] == '-') --from;
    double n = otherwise;
    std::from_chars(v.data() + from, v.data() + v.size(), n);
    return static_cast<int>(std::clamp(n, -1e9, 1e9));
  }
  // A yes, also written as text.
  [[nodiscard]] bool flag(const char* key) const {
    const auto v = base::to_lower(base::trim(arg(key)));
    return v == "true" || v == "yes" || v == "1";
  }
  // Names in a list, or in one text with commas between them.
  [[nodiscard]] std::vector<std::string> names(const char* key) const {
    std::vector<std::string> out;
    for (const auto& s : args.contains(key) && args[key].is_string() ? std::vector{arg(key)} : strings(key)) {
      for (auto& w : base::split_ws(base::replace_all(s, ",", " "))) out.push_back(std::move(w));
    }
    return out;
  }
  // The strings of an array argument; what is no string is left out.
  [[nodiscard]] std::vector<std::string> strings(const char* key) const {
    std::vector<std::string> out;
    if (args.contains(key) && args[key].is_array()) {
      for (const auto& v : args[key]) {
        if (v.is_string()) out.push_back(v.get<std::string>());
      }
    }
    return out;
  }
};

// The texts of the method: the guide (the one of a notes project there) and the reference of the cards.
// Both say the folders of a block as this project calls them (docs/adr/0100). They need no index, so they do not wait for it.
std::optional<std::string> text_tool(const Call& c, const std::filesystem::path& root, const ServerOptions& o) {
  if (c.name != "kk_guide" && c.name != "kk_ksl_reference") return std::nullopt;
  const auto s = project::load_schema(root);
  const auto own = [&](std::string_view path) { return project::in_own_folders(template_text(path), s ? s->project.dirs : project::Dirs{}); };
  if (c.name == "kk_guide") {
    if (s && project::is_notes_project(s->project)) return c.text(own("target/karkas_notes_guide.md"));
    // What is said of the agents of Karkas is for a server that has them (docs/adr/0128).
    return c.text(own("target/karkas_guide_full.md") + (o.model_for ? "\n" + own("target/karkas_guide_agents.md") : std::string()));
  }
  return c.text(own("prompts/ksl_reference.txt") + "\n" + own("prompts/ksl_change_example.txt") + (o.spec_mark ? "\n" + own("prompts/ksl_formula.txt") : std::string()));
}

// The program's agents (ADR 0024) need no index; their turns may be answered on other threads, so they never touch it.
std::optional<std::string> agents_tool(const Call& c, const ServerOptions& o, const std::filesystem::path& project) {
  if (c.name == "kk_task" || c.name == "kk_debug") {
    return c.of(o.start_ticket(c.name == "kk_task" ? "feature" : "bug", c.arg("text"), c.strings("facts"), c.arg("block"), c.arg("agent")));
  }
  if (c.name == "kk_ticket_run") return c.of(o.run_ticket(c.arg("id"), c.flag("force"), c.arg("note"), c.arg("agent")));
  if (c.name == "kk_prototype") {
    json sketch = c.args.is_object() ? c.args : json::object();
    sketch.erase("action");
    if (!o.sends_prototype && c.arg("action") == "send") return c.text("action is view or set: build the schema from it yourself (kk_propose_change)", true);
    return c.of(o.prototype(c.arg("action"), sketch.dump()));
  }
  if (c.name == "kk_implement") {
    auto target = c.arg("target");
    return c.of(o.implement(target.empty() ? std::string("all") : target));
  }
  if (c.name == "kk_agent_next") {
    int wait = std::clamp(c.number("wait_s", 20), 0, 300);
    return response(c.id, turn_result(o.agent_next(c.arg("run"), wait, c.flag("list"), c.arg("after"), c.strings("seen")), false, project));
  }
  if (c.name == "kk_agent_act") {
    int wait = std::clamp(c.number("wait_s", 60), 0, 300);
    std::string calls = c.args.contains("calls") ? c.args["calls"].dump() : "[]";
    const auto r = o.agent_act(c.arg("turn"), c.arg("text"), calls, wait);
    return r ? response(c.id, turn_result(*r, false, project)) : c.of(r);
  }
  return std::nullopt;
}

// kk_now: the state of the work, or a note added to it.
std::string now_tool(const Call& c, analysis::Index& idx, const ServerOptions& o) {
  project::NowNotes add;
  if (c.args.contains("decided")) add.decided.push_back(c.arg("decided"));
  if (c.args.contains("tried")) add.tried.push_back(c.arg("tried"));
  if (c.args.contains("done")) add.done.push_back(c.arg("done"));
  add.next = c.arg("next");
  if (add.empty()) return c.text(analysis::Views(idx).now());
  if (auto r = project::note_now(idx.root(), add); !r) return c.text(r.error().message, true);
  if (add.done.empty()) return c.text("noted\n");
  const auto used = o.used_so_far ? o.used_so_far() : std::string();
  return c.text("noted. With the result tell the user that this chat may be cleared (/clear in Claude Code): a new one gets "
                "the state from kk_now." +
                (used.empty() ? std::string() : " This chat so far: " + used + ".") + "\n");
}

// The ticket of a bug that a text names ("the crash of T-0017 is still possible"), if it is there.
std::optional<project::Ticket> bug_named_in(std::string_view text, const project::TicketStore& store) {
  constexpr std::string_view kDigits = "0123456789";
  for (auto at = text.find("T-"); at != std::string_view::npos; at = text.find("T-", at + 2)) {
    const auto end = std::min(text.find_first_not_of(kDigits, at + 2), text.size());
    if (end == at + 2) continue;
    if (auto t = store.load(std::string(text.substr(at, end - at))); t && t->kind.value == "bug") return *t;
  }
  return std::nullopt;
}

// kk_note_bug: a bug found on the way becomes a ticket for the user; a block that already has an open bug ticket gets no
// second one (ADR 0050), and what is left of a bug goes back to its ticket (docs/adr/0100).
std::string note_bug(const Call& c, analysis::Index& idx, bool agents) {
  auto summary = std::string(base::trim(c.arg("summary")));
  if (summary.empty()) return c.text("summary is required", true);
  std::vector<std::string> facts;
  const auto where = std::string(base::trim(c.arg("where")));
  if (!where.empty()) facts.push_back("found at " + where);
  if (auto e = std::string(base::trim(c.arg("evidence"))); !e.empty()) facts.push_back("evidence " + e);
  project::TicketStore store(idx.root());
  if (const auto of = c.flag("distinct") ? std::nullopt : bug_named_in(summary + "\n" + c.arg("evidence"), store)) {
    const auto way = agents ? fmt::format("give it back to its ticket with kk_ticket_run(id=\"{}\", note=\"what is left and how it shows\")", of->id)
                            : fmt::format("when {} is your task, repair this too before you call it fixed; when it is not, add it there with "
                                          "kk_ticket_append(id=\"{}\", line=\"fact ...\")",
                                          of->id, of->id);
    return c.text(fmt::format("not noted: it names {} ({}). The same symptom, or the same cause by another way, is what is left of that bug and no new one: {}. "
                              "If it is another bug (another symptom, another cause), call again with distinct=true.\n",
                              of->id, of->symptom.value, way));
  }
  // The block it is about.
  std::string block;
  if (const auto* schema = idx.schema(); schema != nullptr) {
    block = project::block_named_in(where, *schema);
    if (block.empty()) block = project::block_named_in(summary, *schema);
    if (!block.empty() && !c.flag("distinct")) {
      auto bugs = project::open_bugs(store, *schema);
      if (bugs) {
        if (auto it = bugs->find(block); it != bugs->end() && !it->second.empty()) {
          const auto& noted = it->second;
          if (noted.size() == 1) {
            return c.text(fmt::format("already noted as {} ({}). Name it in your report. If this is "
                                      "a different bug in {}, call again with distinct=true.\n",
                                      noted[0].id, noted[0].symptom.value, block));
          }
          // Every open ticket of the block, so a repeat of the second one is recognised too.
          std::string list;
          for (const auto& t : noted) list += fmt::format("{}{} ({})", list.empty() ? "" : "; ", t.id, t.symptom.value);
          return c.text(fmt::format("already noted in {}: {}. If one of them is yours, name it in "
                                    "your report; if this is a different bug, call again with "
                                    "distinct=true.\n",
                                    block, list));
        }
      }
    }
  }
  if (!block.empty()) facts.push_back("block " + block);
  auto t = store.create(project::TicketKind::Bug, "agent", summary, facts);
  if (!t) return c.text(t.error().message, true);
  return c.text(fmt::format("noted {} (open, for the user). Do not fix it now, unless it is what is left of the bug you repair: name it in "
                            "your report and go on with your task.\n",
                            t->id));
}

// kk_ticket_view and kk_ticket_append.
std::string ticket_tool(const Call& c, analysis::Index& idx) {
  project::TicketStore store(idx.root());
  std::string tid = c.arg("id");
  if (c.name == "kk_ticket_append") {
    auto r = store.append_line(tid, c.arg("line"));
    if (!r) return c.text(r.error().message, true);
    return c.text("ok\n");
  }
  auto t = store.load(tid);
  if (!t) return c.text(t.error().message, true);
  std::string at = c.arg("at");
  return c.text(at.empty() ? project::write_ticket(*t) : project::path_view(*t, at));
}

// kk_view: a group at level 1, a leaf at level 2, unless the call names one; the model line of the block at the end.
std::string view_tool(const Call& c, analysis::Index& idx, const ServerOptions& o, const analysis::ViewOptions& vo) {
  std::string b = c.arg("block");
  int level = c.number("level", 0);
  if (level == 0) {
    auto snap = idx.snapshot();
    const auto* row = snap.block(b);
    level = row != nullptr && row->kind == "group" ? 1 : 2;
  }
  auto v = analysis::Views(idx).view(b, level, vo);
  if (v && o.model_hint) *v += o.model_hint(b);
  return c.of(v);
}

// kk_drift: the issues of a block, or of the whole project with the warnings counted and shown by example (ADR 0088).
std::string drift_tool(const Call& c, analysis::Index& idx) {
  const auto b = c.arg("block");
  if (!b.empty()) return c.of(analysis::Views(idx).drift(b));
  const auto all = idx.issues();
  constexpr std::size_t kShort = 15;
  if (all.size() <= kShort) return c.of(analysis::Views(idx).drift(""));
  return c.text(project::issues_summary(all) + "(kk_drift(block) lists every one of a block)\n");
}

// kk_shop: a person approves what is taken, and only a person brings a node into imported code (docs/adr/0096).
std::string shop_tool(const Call& c, const std::filesystem::path& root, const ServerOptions& o) {
  shop::Ask ask;
  const auto lines = [&](const char* key) { return c.args.contains(key) && c.args[key].is_string() ? std::vector{c.arg(key)} : c.strings(key); };
  ask.wanted = {.words = c.arg("words"), .functions = lines("functions"), .gives = lines("gives"), .filter = {.group = c.arg("topic")}};
  ask.node = c.arg("node");
  ask.about = c.arg("about");
  ask.needs = lines("needs");
  ask.take = c.names("take");
  ask.how.into = c.arg("into");
  ask.how.language = c.arg("language");
  ask.how.bases = c.names("base");
  ask.how.users = c.names("users");
  ask.join = c.names("join");
  ask.wanted.filter.language = ask.how.language;
  if (!ask.how.bases.empty()) ask.wanted.filter.base = ask.how.bases.front();
  if (const auto newer = c.names("renew"); !newer.empty()) {
    ask.how = {.renew = true};
    ask.take = newer == std::vector<std::string>{"all"} ? std::vector<std::string>{} : newer;
  }
  const auto stands = o.library ? o.library() : std::string();
  auto r = shop::answer(root, shop::open_shop(root), ask, "mcp");
  const bool takes = !ask.take.empty() || ask.how.renew;
  bool applied = false;
  if (r && takes && o.apply) {
    const auto id = r->substr(0, r->find(':')).substr(std::string_view("proposed ").size());
    const auto notes = r->substr(std::min(r->find('\n') + 1, r->size()));
    auto said = o.apply(id);
    applied = !said || !said->empty();
    if (applied) r = std::move(said);
    for (const auto& line : applied ? base::split(notes, '\n') : std::vector<std::string>{}) {
      if (r && line.starts_with("note: ")) *r += line + "\n";
    }
  }
  if (!stands.empty()) (r ? *r : r.error().message) += (r ? "" : "\n") + stands + "\n";
  if (r && takes && !applied) *r += "Stop here: ask the user to review and approve it (karkas-gui tab Changes, or the command above).\n";
  return c.of(r);
}

// The tools that read the index (updated before the call): views, notes, tickets and the services of the program.
std::string index_tool(const Call& c, analysis::Index& idx, const ServerOptions& o) {
  const std::string& name = c.name;
  analysis::ViewOptions vo{c.flag("use")};
  analysis::Views views(idx);
  if (name == "kk_now") return now_tool(c, idx, o);
  if (name == "kk_overview") return c.of(views.overview(vo));
  if (name == "kk_pins") return c.text(o.pins(c.arg("block")));
  if (name == "kk_ready") return c.text(o.ready());
  if (name == "kk_view") return view_tool(c, idx, o, vo);
  if (name == "kk_children") return c.of(views.children(c.arg("block")));
  if (name == "kk_neighbors") {
    std::string dir = c.arg("dir");
    return c.of(views.neighbors(c.arg("block"), c.arg("kind"), dir.empty() ? "both" : dir));
  }
  if (name == "kk_dependents") return c.of(views.dependents(c.arg("block")));
  if (name == "kk_path") return c.of(views.path(c.arg("from"), c.arg("to")));
  if (name == "kk_removal_impact") return c.of(views.removal_impact(c.arg("target"), c.arg("kind"), o.analyzer));
  if (name == "kk_search") return c.of(views.search(c.arg("text")));
  if (name == "kk_locate") return c.of(views.locate(c.arg("text")));
  if (name == "kk_history") return c.of(views.history(c.arg("block"), c.number("n", 10)));
  if (name == "kk_status") return c.of(views.status(c.arg("block")));
  if (name == "kk_probes") return c.of(views.probes(c.arg("target")));
  if (name == "kk_code") return c.of(views.code_of(c.arg("block"), c.arg("name")));
  if (name == "kk_drift") return drift_tool(c, idx);
  if (name == "kk_note_bug") return note_bug(c, idx, static_cast<bool>(o.run_ticket));
  if (name == "kk_ticket_view" || name == "kk_ticket_append") return ticket_tool(c, idx);
  if (name == "kk_run_tests") return c.text(o.run_tests(c.arg("block")));
  if (name == "kk_spec_search") return c.of(o.spec_search(c.arg("task"), c.number("top", 12), c.arg("why")));
  if (name == "kk_spec_card") return c.of(o.spec_card(c.arg("what")));
  if (name == "kk_spec_slice") return c.of(o.spec_slice(c.arg("part"), c.number("budget", 0)));
  if (name == "kk_spec_mark") {
    const auto f = c.args.value("formula", json::object());
    return c.of(o.spec_mark(c.arg("part"), f.is_string() ? f.get<std::string>() : f.dump()));
  }
  if (name == "kk_shop") return shop_tool(c, idx.root(), o);
  if (name == "kk_check") return c.text(o.check());
  if (name == "kk_done") return c.of(o.done(c.arg("summary"), c.arg("ask")));
  if (name == "kk_propose_change") {
    return c.of(o.propose_change(c.arg("reason"), c.arg("diff"), c.arg("lang")).transform([&](const std::string& text) { return short_proposal(text, c.arg("diff")); }));
  }
  if (name == "kk_cut") {
    auto what = c.strings("what");
    if (what.empty()) what = base::split(c.arg("what"), ',');
    return c.of(o.cut(what, c.arg("id"), c.arg("purpose")));
  }
  if (name == "kk_changes") return c.of(o.changes(c.arg("id")).transform([](const std::string& text) { return short_change(text); }));
  if (name == "kk_model_for") return c.of(o.model_for(c.arg("block"), c.arg("role")));
  if (name == "kk_brief") return c.of(o.brief(c.arg("role"), c.arg("block"), c.arg("task")));
  if (name == "kk_review") return c.of(o.review(c.arg("block")));
  return error(c.id, kMethodNotFound, "unknown tool: " + name);
}

}  // namespace

const std::vector<std::string>& Server::supported_versions() {
  static const std::vector<std::string> v = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
  return v;
}

Server::Server(analysis::Index& idx, ServerOptions opts) : idx_(idx), opts_(std::move(opts)) {}

std::string Server::tools_json() const {
  json tools = json::array();
  for (const auto& t : make_tools(opts_)) {
    tools.push_back(json{{"name", t.name}, {"description", t.description}, {"inputSchema", t.schema}});
  }
  return json{{"tools", tools}}.dump();
}

std::optional<std::string> Server::handle(std::string_view line) {
  json msg;
  try {
    msg = json::parse(line);
  } catch (const json::exception& e) {
    return error(nullptr, kParseError, std::string("parse error: ") + e.what());
  }
  if (msg.is_array()) {
    json out = json::array();
    for (const auto& m : msg) {
      if (auto r = handle(m.dump())) out.push_back(json::parse(*r));
    }
    if (out.empty()) return std::nullopt;
    return out.dump();
  }
  if (!msg.is_object() || msg.value("jsonrpc", "") != "2.0" || !msg.contains("method") || !msg["method"].is_string()) {
    return error(msg.is_object() && msg.contains("id") ? msg["id"] : json(nullptr), kInvalidRequest, "invalid request");
  }
  const bool is_notification = !msg.contains("id");
  const json id = is_notification ? json(nullptr) : msg["id"];
  const std::string method = msg["method"];
  const json params = msg.value("params", json::object());
  spdlog::debug("mcp: {}", method);

  if (method == "notifications/initialized") {
    initialized_ = true;
    return std::nullopt;
  }
  if (method.starts_with("notifications/")) return std::nullopt;
  if (is_notification) return std::nullopt;

  try {
    if (method == "initialize") return response(id, initialize_result(opts_, params));
    if (method == "ping") return response(id, json::object());
    if (method == "tools/list") return response(id, json::parse(tools_json()));
    if (method == "tools/call") {
      std::string name = params.value("name", "");
      json args = params.value("arguments", json::object());
      const Call call{id, name, args};
      auto call_tool = [&]() -> std::string {
        auto tools = make_tools(opts_);
        if (std::none_of(tools.begin(), tools.end(), [&](const Tool& t) { return t.name == name; })) {
          return error(id, kInvalidParams, "unknown tool: " + name);
        }
        if (opts_.before_call) opts_.before_call();
        if (auto r = text_tool(call, idx_.root(), opts_)) return *r;
        if (auto r = agents_tool(call, opts_, idx_.root())) return *r;
        std::lock_guard idx_lock(idx_mu_);
        if (auto st = idx_.update({false, opts_.analyzer}); !st) return call.text("index update failed: " + st.error().str(), true);
        return index_tool(call, idx_, opts_);
      };
      // Every call is logged (with its time) so a session can be followed in .karkas/karkas.log.
      auto t0 = std::chrono::steady_clock::now();
      std::string resp = call_tool();
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
      std::string brief = args.dump();
      if (brief.size() > 160) brief = brief.substr(0, 157) + "...";
      bool failed = base::contains(resp, "\"isError\":true") || base::contains(resp, "\"error\":{");
      spdlog::info("mcp: {} {} -> {} in {} ms", name, brief, failed ? "error" : "ok", ms);
      return resp;
    }
  } catch (const std::exception& e) {
    return error(id, kInternalError, e.what());
  }
  return error(id, kMethodNotFound, "method not found: " + method);
}

int Server::serve(std::istream& in, std::ostream& out) {
  std::mutex write_mu;
  std::atomic<bool> closing{false};
  auto write = [&out, &write_mu, &closing](const std::string& s) {
    std::lock_guard lock(write_mu);
    if (closing.load(std::memory_order_relaxed)) return;
    out << s << '\n';
    out.flush();
  };
  struct WorkerSlot {
    std::thread thread;
    std::atomic<bool> done{false};
  };
  std::vector<std::unique_ptr<WorkerSlot>> workers;
  auto reap_finished = [&] {
    std::erase_if(workers, [](std::unique_ptr<WorkerSlot>& w) {
      if (!w->done.load(std::memory_order_acquire)) return false;
      if (w->thread.joinable()) w->thread.join();
      return true;
    });
  };
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line == "\r") continue;
    reap_finished();
    // A turn of an agent waits for its model or its engine for up to minutes: it is answered on
    // its own thread, so other calls — another subagent's turns — go on meanwhile (ADR 0024).
    if (is_async_agent_call(line)) {
      auto slot = std::make_unique<WorkerSlot>();
      WorkerSlot* raw = slot.get();
      slot->thread = std::thread([this, msg = line, &write, raw] {
        if (auto r = handle(msg)) write(*r);
        raw->done.store(true, std::memory_order_release);
      });
      workers.push_back(std::move(slot));
      continue;
    }
    if (auto r = handle(line)) write(*r);
  }
  if (opts_.on_stop) opts_.on_stop();
  for (auto& w : workers) {
    if (w->thread.joinable()) w->thread.join();
  }
  closing.store(true, std::memory_order_relaxed);
  return 0;
}

}  // namespace kk::mcp
