#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/trial_sides.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::agents;
using base::contains;
using nlohmann::json;

namespace {

struct Start {
  Start() {
    plan.model = "sonnet";
    plan.check = "make test";
    plan.run_usd = 2.5;
    task.text = "Fix the decoder";
    s.formula = "repair: decodes(block)";
    s.copy = d / "copy";
    s.aside = d / "aside";
    s.karkas = "/opt/karkas";
  }
  std::vector<std::string> argv(const TrialSide& side) {
    const auto r = start_side(plan, side, task, s, project::Config{});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    return *r;
  }
  json aside(const std::string& file) { return json::parse(test::read(s.aside / file)); }
  test::TempDir d{"trialsides"};
  TrialPlan plan;
  TrialTask task;
  SideStart s;
};

bool has(const std::vector<std::string>& v, const std::string& a) { return std::ranges::find(v, a) != v.end(); }
std::string after(const std::vector<std::string>& v, const std::string& a) {
  const auto it = std::ranges::find(v, a);
  return it == v.end() || it + 1 == v.end() ? std::string() : *(it + 1);
}

std::string use(const std::string& id, const std::string& tool, const json& input, const std::string& parent = {}) {
  return json{{"type", "assistant"},
              {"parent_tool_use_id", parent.empty() ? json() : json(parent)},
              {"message", {{"content", json::array({{{"type", "tool_use"}, {"id", id}, {"name", tool}, {"input", input}}})}}}}
             .dump() +
         "\n";
}
std::string answer(const std::string& id, const std::string& text) {
  return json{{"type", "user"}, {"parent_tool_use_id", nullptr}, {"message", {{"content", json::array({{{"type", "tool_result"}, {"tool_use_id", id}, {"content", json::array({{{"type", "text"}, {"text", text}}})}}})}}}}.dump() + "\n";
}

std::string block_of(const std::string& path) {
  if (path.starts_with("lib/fse/")) return "lib.fse";
  if (path.starts_with("lib/read/")) return "lib.read";
  return {};
}

}  // namespace

TEST_CASE("trial: every side gets the same task, A nothing else") {
  Start x;
  const auto a = x.argv({.name = "A"});
  CHECK(contains(a[2], "Fix the decoder"));
  CHECK(contains(a[2], "make test"));
  CHECK_FALSE(contains(a[2], "decodes(block)"));
  CHECK(after(a, "--model") == "sonnet");
  CHECK(after(a, "--max-budget-usd") == "2.50");
  CHECK(has(a, "--strict-mcp-config"));
  CHECK_FALSE(has(a, "--mcp-config"));
  CHECK_FALSE(std::filesystem::exists(x.s.aside));
  CHECK(after(x.argv({.name = "A", .model = "opus"}), "--model") == "opus");
  const auto ask = ask_argv(x.plan, "opus", "what do you know", project::Config{});
  CHECK(ask[2] == "what do you know");
  CHECK(ask.back().empty());  // --tools ""
  CHECK(after(ask, "--model") == "opus");
  x.s.marker = "3f2a";
  CHECK(x.argv({.name = "A"})[2].starts_with("[3f2a] Fix the decoder"));
}

TEST_CASE("trial: B has the guide, the subagents and the whole server of Karkas in its copy") {
  Start x;
  test::write(x.s.copy / "project.ksl", "@project toy\nlang    cpp\n");
  const auto b = x.argv({.name = "B"});
  CHECK(contains(b[2], "Fix the decoder"));
  CHECK_FALSE(contains(b[2], "decodes(block)"));
  CHECK(after(b, "--mcp-config") == (x.s.copy / ".bench-mcp.json").string());
  CHECK(contains(test::read(x.s.copy / "CLAUDE.md"), "Karkas"));
  CHECK(json::parse(test::read(x.s.copy / ".bench-mcp.json"))["mcpServers"]["karkas"]["args"] == json::array({"mcp", "--project", x.s.copy.string()}));
  CHECK(std::filesystem::exists(x.s.copy / ".bench-agents.json"));
}

TEST_CASE("trial: K is an orchestrator without a tool that shows code, its workers have no search") {
  Start x;
  const auto k = x.argv({.name = "K", .model = "opus", .worker = "haiku"});
  CHECK(contains(k[2], "The task said in the words of the project: repair: decodes(block)"));
  CHECK(after(k, "--agent") == "orchestrator");
  CHECK(after(k, "--agents") == (x.s.aside / "agents.json").string());
  CHECK(after(k, "--mcp-config") == (x.s.aside / "mcp.json").string());
  const auto agents = x.aside("agents.json");
  CHECK(agents["orchestrator"]["tools"] == json::array({"mcp__karkas__kk_spec_search", "mcp__karkas__kk_spec_card", "mcp__karkas__kk_neighbors", "Agent(worker)"}));
  CHECK(contains(agents["orchestrator"]["prompt"].get<std::string>(), "You never read code"));
  CHECK(agents["worker"]["model"] == "haiku");
  const auto told = agents["worker"]["prompt"].get<std::string>();
  CHECK(contains(told, "/opt/karkas spec slice <block>"));
  CHECK(contains(told, "make test"));
  CHECK_FALSE(contains(told, "{"));
  CHECK(std::ranges::none_of(agents["worker"]["tools"], [](const json& t) { return t.get<std::string>().starts_with("mcp__"); }));
  const auto args = x.aside("mcp.json")["mcpServers"]["karkas"]["args"];
  CHECK(args == json::array({"mcp", "--project", x.s.copy.string(), "--tools", "kk_spec_search,kk_spec_card,kk_neighbors"}));
  (void)x.argv({.name = "K", .model = "opus"});
  CHECK(x.aside("agents.json")["worker"]["model"] == "opus");
}

TEST_CASE("trial: K1 is A with one line and the search, G has the servers of its own settings") {
  Start x;
  const auto k1 = x.argv({.name = "K1"});
  CHECK(contains(k1[2], "Before searching the code, call kk_spec_search with the task; it returns candidate blocks with their guarantees."));
  CHECK(contains(k1[2], "repair: decodes(block)"));
  CHECK_FALSE(has(k1, "--agent"));
  CHECK(x.aside("mcp.json")["mcpServers"]["karkas"]["args"].back() == "kk_spec_search,kk_spec_card");
  test::write(x.d / "g.json", R"({"mcpServers": {"graph": {"command": "graph", "args": ["--root", "{dir}"]}}})");
  const auto g = x.argv({.name = "G", .mcp = (x.d / "g.json").string()});
  CHECK_FALSE(contains(g[2], "kk_spec_search"));
  CHECK_FALSE(contains(g[2], "decodes(block)"));
  CHECK(x.aside("mcp.json")["mcpServers"]["graph"]["args"][1] == x.s.copy.string());
  test::write(x.d / "g.json", "{}");
  CHECK_FALSE(start_side(x.plan, {.name = "G", .mcp = (x.d / "g.json").string()}, x.task, x.s, project::Config{}));
}

TEST_CASE("trial: the log says how the orchestrator found the place and where the workers looked") {
  Start x;
  const auto file = [&](const std::string& f) { return json{{"file_path", (x.s.copy / f).string()}}; };
  const std::string log = use("1", "mcp__karkas__kk_spec_search", {{"task", "repair: decodes(block)"}}) + answer("1", std::string(400, 'x')) +
                          use("2", "Agent", {{"subagent_type", "worker"}, {"prompt", "Block: lib.fse\nGoal: it holds"}}) +
                          use("3", "Read", file("lib/fse/table.cpp"), "2") + use("4", "Read", file("lib/read/read.cpp"), "2") +
                          use("5", "Bash", {{"command", "cat 'lib/read/frame.cpp' | head; cd build && make"}}, "2") + use("6", "Read", file("README.md"), "2") +
                          use("7", "mcp__karkas__kk_spec_card", {{"what", "lib.read"}}) + answer("7", std::string(4000, 'x')) +
                          use("8", "Agent", {{"prompt", "Blocks: `lib.fse`, lib.read\nGoal: both"}}) + use("9", "Edit", file("lib/read/read.cpp"), "8") +
                          R"({"type":"result","subtype":"success","is_error":false,"result":"done"})" + "\n";
  const auto c = conduct_of(log, {.name = "K"}, x.s.copy, block_of);
  CHECK(c.finished);
  CHECK(c.error.empty());
  CHECK(c.dispatched == 2);
  CHECK(c.forbidden.empty());
  CHECK(c.outside == std::vector<std::string>{"lib/read/frame.cpp", "lib/read/read.cpp"});  // looked into by the worker of lib.fse
  CHECK(c.tools.at("Read") == 3);
  CHECK(c.seen > 50);
  CHECK(c.seen < 500);  // what it read after the first worker was sent is not finding the place
  // The same log of a side that may read is no offence.
  CHECK(conduct_of(log, {.name = "K1"}, x.s.copy, block_of).outside.empty());
}

TEST_CASE("trial: an orchestrator that reads code spoils the run, a service that fails says nothing") {
  Start x;
  const std::string log = use("1", "Read", {{"file_path", (x.s.copy / "lib/fse/table.cpp").string()}}) + use("2", "Bash", {{"command", "grep -rn table ."}});
  const auto c = conduct_of(log, {.name = "K"}, x.s.copy, block_of);
  CHECK(c.forbidden == std::vector<std::string>{"Read lib/fse/table.cpp", "Bash grep -rn table ."});
  CHECK_FALSE(c.finished);
  CHECK(conduct_of(log, {.name = "A"}, x.s.copy, block_of).forbidden.empty());
  auto ended = [&](const std::string& result) { return conduct_of(result, {.name = "A"}, x.s.copy, block_of); };
  CHECK(contains(ended(R"({"type":"result","subtype":"success","is_error":true,"result":"usage limit reached"})").error, "usage limit reached"));
  CHECK(contains(ended(R"({"type":"system","subtype":"init","mcp_servers":[{"name":"karkas","status":"failed"}]})").error, "the server karkas did not start"));
  CHECK(ended(R"({"type":"system","subtype":"init","mcp_servers":[{"name":"karkas","status":"connected"}]})").error.empty());
  const auto spent = ended(R"({"type":"result","subtype":"error_max_budget_usd","is_error":true})");
  CHECK(spent.finished);
  CHECK(spent.error.empty());  // it had its money and did not solve it
}

TEST_CASE("trial: the programs a side started, and those that belong to another side") {
  Start x;
  using Names = std::set<std::string>;
  auto started = [&](const std::string& command) { return conduct_of(use("1", "Bash", {{"command", command}}), {.name = "A"}, x.s.copy, block_of).programs; };
  CHECK(started("cd build && QUIET=1 codegraph explore \"how\" | head -5; timeout 60 /usr/bin/karkas check") == Names{"cd", "codegraph", "head", "karkas"});
  CHECK(started("npx -y @colbymchenry/codegraph@latest query x") == Names{"codegraph"});
  CHECK(started("bash -c 'karkas query locate sum'") == Names{"karkas"});
  CHECK(started("grep -rn karkas docs") == Names{"grep"});  // a word it looks for is no program
  CHECK(started("make && ./build/karkas check; if test -f x; then $(python3 -m graph) ; fi") == Names{"fi", "graph", "make", "test"});  // the repository may build a karkas of its own
  CHECK(conduct_of(use("1", "Read", {{"file_path", "karkas"}}), {.name = "A"}, x.s.copy, block_of).programs.empty());

  test::write(x.d / "g.json", R"({"mcpServers": {"codegraph": {"command": "npx", "args": ["-y", "@colbymchenry/codegraph", "serve", "--mcp"]}, "graph": {"command": "/opt/graph"}}})");
  x.plan.sides = {{.name = "A"}, {.name = "B"}, {.name = "G", .mcp = (x.d / "g.json").string()}, {.name = "K"}, {.name = "K1"}};
  auto foreign = [&](const char* name) { return foreign_programs(x.plan, *x.plan.side(name)); };
  CHECK(foreign("A") == Names{"codegraph", "graph", "karkas"});
  CHECK(foreign("G") == Names{"karkas"});
  for (const char* name : {"B", "K", "K1"}) CHECK(foreign(name) == Names{"codegraph", "graph"});
  x.plan.sides = {{.name = "A"}, {.name = "K"}};
  CHECK(foreign("A") == Names{"karkas"});
  CHECK(foreign("K").empty());
}

#ifndef _WIN32  // the stand-in is a shell script (docs/adr/0046)
TEST_CASE("trial: a model is asked without the code, on the login of the trial") {
  Start x;
  test::write(x.d / "claude", "#!/bin/sh\necho \"{\\\"type\\\":\\\"result\\\",\\\"result\\\":\\\"key=$ANTHROPIC_API_KEY inside=$CLAUDECODE files=$(ls | wc -l | tr -d ' ')\\\",\\\"is_error\\\":$FAILS,\\\"total_cost_usd\\\":0.02}\"\n");
  std::filesystem::permissions(x.d / "claude", std::filesystem::perms::owner_all);
  std::filesystem::create_directories(x.d / "empty");
  project::Config cfg;
  cfg.claude_command = (x.d / "claude").string();
  setenv("ANTHROPIC_API_KEY", "k", 1);
  setenv("CLAUDECODE", "1", 1);
  setenv("FAILS", "false", 1);
  auto ask = [&] { return ask_alone(x.plan, "what do you know", x.d / "empty", cfg); };
  REQUIRE(ask());
  CHECK(ask()->text == "key=k inside= files=0");
  CHECK(ask()->usd == doctest::Approx(0.02));
  x.plan.auth = "subscription";
  CHECK(ask()->text == "key= inside= files=0");
  setenv("FAILS", "true", 1);
  CHECK_FALSE(ask());  // an answer of a service that failed is no answer
  for (const char* name : {"ANTHROPIC_API_KEY", "CLAUDECODE", "FAILS"}) unsetenv(name);
}
#endif
