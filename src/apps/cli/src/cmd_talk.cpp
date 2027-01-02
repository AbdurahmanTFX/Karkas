// karkas talk "<message>": the assistant of the chat (docs/adr/0098). It answers, or has the work done and tells what came of it. The answer
// goes to stdout; what is said and done before it, line by line, to stderr.
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "app.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/talk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/mcp/server.hpp"
#include "kk/project/conversation.hpp"
#include "project_tools.hpp"

namespace kk::cli {

namespace {

using json = nlohmann::json;
using Line = project::ConversationLine;

// What the assistant looks things up with. Its own tools start the work, its context has the overview.
const std::vector<std::string> kLooking = {"kk_view",         "kk_locate",       "kk_search",         "kk_code",       "kk_dependents", "kk_removal_impact", "kk_history",     "kk_status",
                                           "kk_ticket_view",  "kk_changes",      "kk_ready",          "kk_now",        "kk_pins",       "kk_check",          "kk_run_tests",   "kk_propose_change", "kk_cut",
                                           "kk_note_bug",     "kk_ksl_reference", "kk_shop",          "kk_spec_search", "kk_spec_card", "kk_spec_slice"};

std::vector<agents::Tool> tools_of(const mcp::Server& server) {
  std::vector<agents::Tool> out;
  const auto listed = json::parse(server.tools_json());  // has a name: a part of a temporary is gone before the loop begins, up to GCC 14
  for (const auto& t : listed.at("tools")) {
    out.push_back({t.at("name").get<std::string>(), t.value("description", ""), t.at("inputSchema").dump()});
  }
  return out;
}

agents::ToolOutcome use(mcp::Server& server, const agents::ToolCall& c) {
  const json call = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", c.name}, {"arguments", json::parse(c.input_json, nullptr, false)}}}};
  const auto answer = json::parse(server.handle(base::dump_json(call)).value_or(""), nullptr, false);
  if (!answer.is_object()) return {.content = "no answer", .is_error = true};
  if (answer.contains("error")) return {.content = base::json_str(answer["error"], "message"), .is_error = true};
  agents::ToolOutcome out;
  const auto& result = answer.at("result");
  for (const auto& part : result.value("content", json::array())) out.content += base::json_str(part, "text");
  out.is_error = result.value("isError", false);
  return out;
}

// Another command of the program on this project. Its progress goes on to the human, the rest is the result.
agents::ToolOutcome run_command(const fs::path& root, const std::vector<std::string>& args) {
  base::RunOptions o;
  o.argv = {base::self_executable().string(), "--project", root.string()};
  o.argv.insert(o.argv.end(), args.begin(), args.end());
  o.cwd = root;
  o.clean_env = false;  // its agents need the keys this program has
  o.timeout = std::chrono::hours(12);
  o.stop = [] { return base::cancel_requested(); };
  o.stop_time = std::chrono::seconds(30);  // its agents finish their journals, as those of this program do
  std::string rest;
  agents::ToolOutcome out;
  const auto line_came = [&out](std::string_view line) {
    if (line.starts_with("· ")) {
      std::cerr << line << "\n";
    } else {
      out.content.append(line).append("\n");
    }
  };
  o.on_output = [&](std::string_view piece) {
    rest += piece;
    for (auto end = rest.find('\n'); end != std::string::npos; end = rest.find('\n')) {
      line_came(std::string_view(rest).substr(0, end));
      rest.erase(0, end + 1);
    }
  };
  const auto r = base::run(o);
  if (!r) return {.content = r.error().message, .is_error = true};
  if (!rest.empty()) line_came(rest);
  out.is_error = !r->ok();
  if (r->stopped) {
    out.content += "(stopped by the human)\n";
  } else if (out.is_error) {
    out.content += fmt::format("(exit code {})\n", r->exit_code);
  }
  return out;
}

void record(const fs::path& root, Line::Kind kind, const std::string& text) { (void)project::add_to_conversation(root, {.kind = kind, .text = text, .mode = "talk"}); }

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("talk", "talk with the assistant: it knows the project, answers, and has what you ask for done by the agents");
  static std::string message, ticket, approve;
  static std::vector<std::string> blocks;
  static bool recorded = false;
  cmd->add_option("message", message, "what you say")->required();
  cmd->add_option("--block", blocks, "the block the message is about: work stays inside it; repeat it for several (or a,b)");
  cmd->add_option("--ticket", ticket, "the ticket the message is about");
  cmd->add_option("--approve", approve, "what you approve with the message: L0, api or a change C-NNNN; it is done before the assistant reads it");
  cmd->add_flag("--recorded", recorded, "for karkas-gui: it keeps the conversation (.karkas/chat.jsonl) and has written the message to it");
  cmd->callback([&app] {
    needs_agents(app);
    const auto root = app.root();
    agents::TalkOptions o;
    o.message = message;
    o.scope = base::join(blocks, ", ");
    o.ticket = ticket;
    o.approve = approve;
    o.before = project::load_conversation(root);
    if (recorded) {
      const auto last = std::find_if(o.before.rbegin(), o.before.rend(), [](const Line& l) { return l.kind == Line::Kind::User; });
      if (last != o.before.rend()) o.before.erase(std::prev(last.base()), o.before.end());
    }
    auto e = engine(app, false);
    if (!recorded) {
      const std::string scope = !o.scope.empty() ? "block " + o.scope : !ticket.empty() ? "ticket " + ticket : "";
      (void)project::add_to_conversation(root, {.kind = Line::Kind::User, .text = message, .mode = "talk", .ticket = ticket, .scope = scope});
    }
    const auto idx = open_index(root);  // which tools there are depends on the schema, and an index has it only once it was updated
    auto options = project_tools(root, *idx, "assistant");
    options.only_tools = kLooking;
    mcp::Server server(*idx, options);
    o.tools = tools_of(server);
    o.use = [&server](const agents::ToolCall& c) { return use(server, c); };
    o.command = [&root](const std::vector<std::string>& args) { return run_command(root, args); };
    o.said = [&root](const std::string& words) {
      if (recorded) {
        std::cerr << "» " << base::dump_json(words) << "\n";  // one line for the window
        return;
      }
      std::cerr << words << "\n";
      record(root, Line::Kind::Said, words);
    };
    const auto answer = e->talk(o);
    if (!recorded) {
      if (answer) {
        record(root, Line::Kind::Result, std::string(base::trim(*answer)));
      } else {
        record(root, Line::Kind::Error, answer.error().message);
      }
    }
    out(answer);
    std::fclose(stdout);  // the answer is whole: who reads it need not wait for the session of a client that still ends
  });
});

}  // namespace
}  // namespace kk::cli
