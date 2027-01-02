// Karkas as a tool of the user's AI (docs/adr/0123), as the program does it: the server, the hooks, the commands.
#include <doctest/doctest.h>
#include <fmt/format.h>

#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

#ifndef _WIN32
namespace {

struct Game {
  TempDir t{"tool"};
  std::filesystem::path root = t / "game";
  explicit Game(const std::string& settings = "[agents]\nmode = \"tool\"\nauto_approve = true\n[project]\nrun_command = \"echo 3\"\n[test]\ncommand = \"true\"\n[done]\nwait_s = 1\n") {
    write(root / "project.ksl", "@project game\nlang    python\n");
    write(root / "karkas.toml", settings);
    write(root / "blocks/score/block.ksl", "@block score\npurpose counts points\nkind leaf\nthread any\nfn total(items) -> int\ninv the sum of all points\n");
    write(root / "blocks/score/score.py", "def total(items):\n    return sum(items)\n");
    write(root / "blocks/score/tests/contract/test_score.py", "from score import total\ndef test_total():\n    assert total([1, 2]) == 3\n");
    write(root / "blocks/app/block.ksl", "@block app\npurpose runs the game\nkind entry\nthread main\ncall score:total\n");
    write(root / "blocks/app/app.py", "from score import total\nprint(total([1, 2]))\n");
  }
  // What the program says for these words, with `input` on its standard input.
  std::string karkas(const std::string& args, int code = 0, const std::string& input = "") const {
    write(t / "input", input);
    base::RunOptions o;
    o.argv = base::shell_argv(std::string("exec '") + KK_KARKAS + "' " + args + " < '" + (t.path() / "input").string() + "' 2> '" + (t.path() / "err").string() + "'");
    o.cwd = root;
    o.env = {{"XDG_CONFIG_HOME", (t.path() / "nobody").string()}, {"XDG_DATA_HOME", (t.path() / "data").string()}, {"DEEPSEEK_API_KEY", "a key that lies about"}, {"CLAUDE_CODE_SESSION_ID", "the one that asks"}};
    OwnAgents::hand_on(o.env);
    if (const char* block = std::getenv("KARKAS_HANDED")) o.env["KARKAS_HANDED"] = block;
    o.timeout = std::chrono::seconds(120);
    const auto r = base::run(o);
    REQUIRE(r);
    CAPTURE(args);
    REQUIRE_MESSAGE(r->exit_code == code, r->output, read(t / "err"));
    return r->output;
  }
  // The answers of the MCP server to these calls, one text each; the first one is the list of tools.
  std::vector<std::string> served(const std::vector<std::pair<std::string, json>>& calls, const std::string& client = "a client") const {
    std::string in = json{{"jsonrpc", "2.0"}, {"id", 0}, {"method", "initialize"}, {"params", {{"protocolVersion", "2025-06-18"}, {"clientInfo", {{"name", client}}}}}}.dump() + "\n" +
                     json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}}.dump() + "\n";
    for (std::size_t i = 0; i < calls.size(); ++i) {
      in += json{{"jsonrpc", "2.0"}, {"id", i + 2}, {"method", "tools/call"}, {"params", {{"name", calls[i].first}, {"arguments", calls[i].second}}}}.dump() + "\n";
    }
    std::vector<std::string> out;
    for (const auto& line : base::split(karkas("mcp", 0, in), '\n')) {
      const auto j = json::parse(line);
      if (j["id"] == 0) out.push_back(j["result"]["instructions"]);
      else if (j["id"] == 1) out.push_back(j["result"]["tools"].dump());
      else out.push_back(j.contains("result") ? j["result"]["content"][0]["text"].get<std::string>() : j.dump());
    }
    REQUIRE(out.size() == calls.size() + 2);
    return out;
  }
};

const std::string kBonus = "+ @block bonus\n+ purpose extra points for speed\n+ kind leaf\n+ thread any\n+ fn extra(seconds) -> int\n+ inv never below zero\n~ @block app\n+ call bonus:extra\n";

}  // namespace

TEST_CASE("tool: the server offers what an AI needs that does the work itself") {
  Game g;
  const auto said = g.served({{"kk_propose_change", {{"reason", "a bonus"}, {"diff", kBonus}}},
                              {"kk_prototype", {{"action", "send"}}},
                              {"kk_done", {{"ask", "how much is a second worth?"}}},
                              {"kk_view", {{"block", "score"}}}});
  CHECK_MESSAGE(base::contains(said[0], "kk_done(summary)"), said[0]);
  CHECK(said[0].size() <= 2048);
  for (const char* there : {"\"kk_done\"", "\"kk_propose_change\"", "\"kk_locate\"", "\"kk_prototype\"", "\"kk_run_tests\"", "\"kk_now\""}) CHECK_MESSAGE(base::contains(said[1], there), there);
  for (const char* gone : {"\"kk_task\"", "\"kk_debug\"", "\"kk_ticket_run\"", "\"kk_implement\"", "\"kk_agent_next\"", "\"kk_agent_act\"", "\"kk_model_for\"", "\"send\""}) {
    CHECK_FALSE_MESSAGE(base::contains(said[1], gone), gone);
  }
  CHECK_MESSAGE(said[2].starts_with("applied C-0001"), said[2]);
  CHECK_FALSE_MESSAGE(base::contains(said[2], "karkas implement"), said[2]);
  CHECK(std::filesystem::exists(g.root / "blocks/bonus/block.ksl"));
  CHECK_MESSAGE(base::contains(said[3], "action is view or set"), said[3]);
  CHECK(said[4] == "noted: ask the user now\n");
  CHECK_FALSE_MESSAGE(base::contains(said[5], "karkas-"), said[5]);  // no subagent of a tier
}

TEST_CASE("tool: an AI takes a role with its order for a subagent, a project adds its own (ADR 0126)") {
  Game g;
  write(g.root / ".karkas/roles/money.md", "---\nfor: checks every sum\nbase: tester\n---\nWhole cents.\n");
  const auto said = g.served({{"kk_brief", json::object()},
                              {"kk_brief", {{"role", "checker"}, {"block", "score"}, {"task", "is the sum right for nothing?"}}},
                              {"kk_brief", {{"role", "money"}, {"block", "score"}}},
                              {"kk_brief", {{"role", "finder"}, {"task", "it prints 4"}}},
                              {"kk_brief", {{"block", "score"}, {"task", "count faster"}}},
                              {"kk_brief", {{"role", "painter"}, {"block", "score"}}}});
  CHECK_MESSAGE(base::contains(said[0], "kk_brief(role, block, task)"), said[0]);
  for (const char* role : {"architect", "worker", "tester", "checker", "finder", "designer"}) CHECK_MESSAGE(base::contains(said[2], fmt::format("\n  {} — ", role)), said[2]);
  CHECK_MESSAGE(base::contains(said[2], "\n  money — checks every sum (of this project, stands on tester: .karkas/roles/money.md)"), said[2]);
  CHECK_MESSAGE(said[3].starts_with("# Brief for a subagent: checker — block score\n"), said[3]);
  CHECK(base::contains(said[3], "Task: is the sum right for nothing?"));
  CHECK(base::contains(said[3], "- the sum of all points"));
  CHECK(base::contains(said[4], "\nWhole cents.\n"));
  CHECK_MESSAGE(said[5].starts_with("# Brief for a subagent: finder — the project game\n"), said[5]);
  CHECK_MESSAGE(said[6].starts_with("# Brief for a subagent: worker — block score\n"), said[6]);  // no tiers here: the order is whole by itself
  CHECK_MESSAGE(base::contains(said[7], "no role painter: architect, worker"), said[7]);
  CHECK_FALSE(std::filesystem::exists(g.root / ".claude"));  // nobody asked for files of Claude Code
  // The same in a terminal.
  CHECK(g.karkas("brief score --role money") == said[4]);
  CHECK(g.karkas("brief") == said[2]);
  CHECK(g.karkas("brief --role finder --task 'it prints 4'") == said[5]);
}

TEST_CASE("tool: Claude Code gets the roles as subagents, one added later too (ADR 0126)") {
  Game g;
  const auto agent = [&](const char* role) { return g.root / ".claude/agents" / (std::string("karkas-") + role + ".md"); };
  const auto out = g.karkas("ai connect claude");
  CHECK_MESSAGE(base::contains(out, "karkas-checker.md"), out);
  CHECK(base::contains(read(agent("checker")), "\nname: karkas-checker\n"));
  write(g.root / ".karkas/roles/money.md", "---\nfor: checks every sum\nbase: tester\n---\nWhole cents.\n");
  CHECK_FALSE(std::filesystem::exists(agent("money")));
  g.served({{"kk_brief", json::object()}});
  CHECK(base::contains(read(agent("money")), "\nWhole cents.\n"));
  std::filesystem::remove(g.root / ".karkas/roles/money.md");
  g.karkas("gen agents");
  CHECK_FALSE(std::filesystem::exists(agent("money")));
  CHECK(std::filesystem::exists(agent("worker")));
}

TEST_CASE("tool: a change waits for the user when they want it, and when it breaks code others wrote") {
  Game asks("[agents]\nmode = \"tool\"\n");
  CHECK(asks.served({{"kk_propose_change", {{"reason", "a bonus"}, {"diff", kBonus}}}})[2].starts_with("proposed C-0001. Stop here"));
  {
    const OwnAgents on;
    Game agents("[agents]\nmode = \"api\"\nauto_approve = true\n");
    CHECK(agents.served({{"kk_propose_change", {{"reason", "a bonus"}, {"diff", kBonus}}}})[2].starts_with("proposed C-0001. Stop here"));
  }
  Game g;
  const json other = {{"reason", "points of a team"}, {"diff", "~ @block score\n- fn total(items) -> int\n+ fn total(items, team) -> int\n"}};
  CHECK(g.served({{"kk_propose_change", other}})[2].starts_with("applied C-0001"));  // its own code
  Game imported;
  write(imported.root / "lib/old.py", "def old():\n    return 1\n");
  write(imported.root / "blocks/old/block.ksl", "@block old\npurpose was there before\nkind leaf\nthread any\nfiles lib/old.py\nfn old() -> int\n");
  const auto said = imported.served({{"kk_propose_change", other}, {"kk_propose_change", {{"reason", "a bonus"}, {"diff", kBonus}}}});
  CHECK_MESSAGE(said[2].starts_with("proposed C-0001. it is not applied at once, because score:total is called by app; Stop here"), said[2]);
  CHECK_MESSAGE(said[3].starts_with("applied C-0002"), said[3]);
  // One that is refused is not applied.
  CHECK_FALSE(base::contains(imported.served({{"kk_propose_change", {{"reason", "x"}, {"diff", "~ @block nobody\n+ inv x\n"}}}})[2], "applied"));
}

TEST_CASE("tool: the first change says the language of a project that has none yet") {
  Game g("[agents]\nmode = \"tool\"\nauto_approve = true\n");
  std::filesystem::remove_all(g.root / "blocks");
  write(g.root / "project.ksl", "@project game\nlang    auto\n");
  const std::string app = "+ @block app\n+ purpose runs the game\n+ kind entry\n+ thread main\n";
  const auto propose = [&](const std::string& diff, const std::string& lang) { return g.served({{"kk_propose_change", {{"reason", "the schema"}, {"diff", diff}, {"lang", lang}}}})[2]; };
  CHECK_MESSAGE(base::contains(propose(app, "pyton"), "no language 'pyton'"), "a word that is none");
  CHECK(base::contains(read(g.root / "project.ksl"), "lang    auto"));
  const auto said = propose(app, "python");
  CHECK_MESSAGE(said.starts_with("applied C-0001"), said);
  CHECK(base::contains(read(g.root / "project.ksl"), "lang    python\n"));
  CHECK_MESSAGE(base::contains(read(g.root / "karkas.toml"), "pytest"), read(g.root / "karkas.toml"));
  CHECK_MESSAGE(base::contains(propose("~ @block app\n- purpose runs the game\n+ purpose runs the whole game\n", "go"), "the project is in python already"), "it has one");
  CHECK(propose("~ @block app\n- purpose runs the game\n+ purpose runs the whole game\n", "python").starts_with("applied C-0002"));  // the same one said again
}

TEST_CASE("tool: a ready block is there with its code as soon as it is taken") {
  Game g("[agents]\nmode = \"tool\"\nauto_approve = true\n[shop]\nfolders = [\"nodes\"]\n");
  write(g.root / "nodes/doubler/node.ksl",
        "@node doubler\nby      me\nfind    double twice\ngroup   data\nversion 1\n\n@block doubler\npurpose doubles a number\nkind    leaf\nthread  any\nest     S\n"
        "fn      double(n) -> int\ninv     the result is twice the number\ngive    doubler.G1 computes(double) ev=double\nproof   doubler.G1 \"twice\"\n");
  write(g.root / "nodes/doubler/python/doubler.py", "def double(n):\n    return 2 * n\n");
  const auto said = g.served({{"kk_shop", {{"take", {"doubler"}}, {"users", {"app"}}}}})[2];
  CHECK_MESSAGE(said.starts_with("applied C-0001"), said);
  CHECK_MESSAGE(base::contains(said, "from the library: doubler"), said);
  CHECK_FALSE_MESSAGE(base::contains(said, "Stop here"), said);
  CHECK(std::filesystem::exists(g.root / "blocks/doubler/doubler.py"));
}

TEST_CASE("tool: that a change waits is asked at each call, also of a ready block") {
  Game g("[agents]\nmode = \"tool\"\nauto_approve = true\n[shop]\nfolders = [\"nodes\"]\n");
  write(g.root / "nodes/doubler/node.ksl",
        "@node doubler\nby      me\nfind    double twice\ngroup   data\nversion 1\n\n@block doubler\npurpose doubles a number\nkind    leaf\nthread  any\nest     S\n"
        "fn      double(n) -> int\ninv     the result is twice the number\ngive    doubler.G1 computes(double) ev=double\nproof   doubler.G1 \"twice\"\n");
  write(g.root / "nodes/doubler/python/doubler.py", "def double(n):\n    return 2 * n\n");
  write(g.t / "first", json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "ping"}}.dump() + "\n");
  write(g.t / "then", json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"}, {"params", {{"name", "kk_shop"}, {"arguments", {{"take", {"doubler"}}, {"users", {"app"}}}}}}}.dump() + "\n");
  const auto at = [&](const char* name) { return "'" + (g.t.path() / name).string() + "'"; };
  // The person turns it off while the server runs.
  write(g.t / "talk.sh", "( cat " + at("first") + "; until [ -s " + at("said") + " ]; do sleep 0.05; done; sed -i 's/auto_approve = true/auto_approve = false/' karkas.toml; cat " + at("then") + " ) | '" +
                             KK_KARKAS + "' mcp > " + at("said") + " 2>/dev/null\n");
  base::RunOptions o;
  o.argv = {"sh", (g.t / "talk.sh").string()};
  o.cwd = g.root;
  o.env = {{"XDG_CONFIG_HOME", (g.t.path() / "nobody").string()}, {"XDG_DATA_HOME", (g.t.path() / "data").string()}};
  o.timeout = std::chrono::seconds(60);
  REQUIRE(base::run(o));
  const auto lines = base::split(read(g.t / "said"), '\n');
  REQUIRE(lines.size() >= 2);
  const auto said = json::parse(lines[1])["result"]["content"][0]["text"].get<std::string>();
  CHECK_MESSAGE(said.starts_with("proposed C-0001"), said);
  CHECK_MESSAGE(base::contains(said, "Stop here"), said);
  CHECK_FALSE(std::filesystem::exists(g.root / "blocks/doubler/doubler.py"));
}

TEST_CASE("tool: a client without hooks gets its way back from the server, one with hooks has it") {
  Game g;
  const auto before = read(g.root / "blocks/app/block.ksl");
  const json change = {{"reason", "a bonus"}, {"diff", kBonus}};
  const auto said = g.served({{"kk_now", json::object()}, {"kk_propose_change", change}});
  CHECK_MESSAGE(said[3].starts_with("applied C-0001"), said[3]);
  CHECK(base::split(g.karkas("undo --list"), '\n').size() == 1);
  g.karkas("undo");
  CHECK_FALSE(std::filesystem::exists(g.root / "blocks/bonus"));
  CHECK(read(g.root / "blocks/app/block.ksl") == before);
  // What was done is the start of the next task of the same chat.
  Game two;
  const auto promise = [](const std::string& what) { return json{{"reason", what}, {"diff", "~ @block score\n+ inv " + what + "\n"}}; };
  const auto twice = two.served({{"kk_propose_change", promise("nothing counts zero")}, {"kk_done", {{"summary", "a start"}}}, {"kk_propose_change", promise("no point is lost")}});
  CHECK_MESSAGE(twice[3].starts_with("DONE"), twice[3]);
  CHECK(base::split(two.karkas("undo --list"), '\n').size() == 2);
  Game hooked;
  hooked.karkas("snapshot --hook", 0, json{{"session_id", "c1"}, {"prompt", "a bonus"}}.dump());
  write(hooked.root / ".claude/settings.json", json{{"hooks", {{"UserPromptSubmit", {{{"hooks", {{{"type", "command"}, {"command", "\"/x/karkas\" snapshot --hook"}}}}}}}}}}.dump());
  hooked.served({{"kk_now", json::object()}, {"kk_propose_change", change}}, "claude-code");
  const auto list = hooked.karkas("undo --list");
  CHECK_MESSAGE(base::split(list, '\n').size() == 1, list);
  CHECK(base::contains(list, "a bonus"));
}

TEST_CASE("tool: a project that lost its cards or everything comes back") {
  Game g;
  g.karkas("snapshot before");
  std::filesystem::remove(g.root / "project.ksl");
  CHECK(base::contains(g.karkas("undo"), "back, was deleted: project.ksl"));
  for (const auto& e : std::filesystem::directory_iterator(g.root)) std::filesystem::remove_all(e.path());
  g.karkas("undo");
  CHECK(std::filesystem::exists(g.root / "blocks/score/score.py"));
  std::filesystem::remove(g.root / "project.ksl");
  g.karkas("snapshot --hook", 0, json{{"session_id", "c1"}, {"prompt", "x"}}.dump());  // no project: silence
  g.karkas("undo --list");
}

TEST_CASE("tool: a change that waits keeps its language until it is approved") {
  Game g("[agents]\nmode = \"tool\"\n");
  std::filesystem::remove_all(g.root / "blocks");
  write(g.root / "project.ksl", "@project game\nlang    auto\n");
  const auto said = g.served({{"kk_propose_change", {{"reason", "the schema"}, {"diff", "+ @block app\n+ purpose runs the game\n+ kind entry\n+ thread main\n"}, {"lang", "javascript html css"}}}})[2];
  CHECK(said.starts_with("proposed C-0001"));
  CHECK(base::contains(read(g.root / "project.ksl"), "lang    auto"));
  g.karkas("approve C-0001");
  CHECK(base::contains(read(g.root / "project.ksl"), "lang    javascript html css\n"));
}

TEST_CASE("tool: the agents of Karkas are off, and it says what to do instead") {
  Game g;
  for (const char* args : {"task 'a bonus'", "debug 'no points'", "implement all", "design 'a game'", "expand --all", "ticket run T-0001", "talk 'hello'"}) {
    g.karkas(args, 1);
    CHECK_MESSAGE(base::contains(read(g.t / "err"), "your own AI does the work in its chat. Connect it: karkas ai connect claude"), args);
  }
  CHECK(g.karkas("mode").starts_with("mode tool"));
  CHECK(g.karkas("mode tool").starts_with("mode tool"));
}

TEST_CASE("tool: the agents of Karkas are switched off in both modes, no command and no setting brings them (ADR 0128)") {
  const std::string off = "the agents of Karkas are switched off for now";
  const std::string models = "[models.cheap]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\nbase_url = \"https://api.deepseek.com/v1\"\napi_key_env = \"DEEPSEEK_API_KEY\"\n";
  const std::string before = "[agents]\nmode = \"api\"\nauto_approve = true\n" + models;
  Game g(before);
  for (const char* args : {"mode api", "mode mcp", "mode --client claude", "ai use deepseek", "llm ping", "llm tokens --text hi", "shop ask cache", "init ../own --lang python --ai deepseek"}) {
    g.karkas(args, 1);
    CHECK_MESSAGE(base::contains(read(g.t / "err"), off), args, ": ", read(g.t / "err"));
  }
  CHECK_FALSE(std::filesystem::exists(g.t / "own"));  // refused before anything is made
  CHECK(read(g.root / "karkas.toml") == before);

  // The project that has the mode is one of the user's AI, and it is told why.
  const auto mode = g.karkas("mode");
  CHECK_MESSAGE(base::contains(mode, "\nmode tool"), mode);
  CHECK_MESSAGE(mode.starts_with("the settings say mode = \"api\": " + off), mode);
  g.karkas("task 'a bonus'", 1);
  CHECK_MESSAGE(base::contains(read(g.t / "err"), off), read(g.t / "err"));
  const auto served = g.served({});
  CHECK(base::contains(served[1], "\"kk_propose_change\""));
  CHECK_FALSE(base::contains(served[1], "\"kk_task\""));
  // Nothing that is said of the AIs offers one of them.
  for (const char* args : {"ai --no-probe", "ai", "ai --all"}) {
    const auto said = g.karkas(args);
    CHECK_MESSAGE(!base::contains(said, "ai use"), said);
    CHECK_MESSAGE(!base::contains(said, "API providers"), said);
    CHECK_MESSAGE(!base::contains(said, "API key"), said);
    CHECK_MESSAGE(base::contains(said, "karkas ai connect"), said);
  }
  CHECK_FALSE(base::contains(g.karkas("--help"), "who does the work"));
  CHECK_FALSE(base::contains(g.karkas("ai connect --help"), "--keep-mode"));
  // One that was served by a client has them no more either, and nothing is written in its file.
  Game served_by_client("[agents]\nmode = \"mcp\"\n");
  CHECK(served_by_client.karkas("mode").starts_with("the settings say mode = \"mcp\": " + off));
  CHECK_FALSE(base::contains(served_by_client.served({})[1], "\"kk_agent_next\""));
  CHECK(read(served_by_client.root / "karkas.toml") == "[agents]\nmode = \"mcp\"\n");
  // The notes have an assistant that is one of these agents.
  g.karkas("init ../notes --notes");
  g.karkas("-C ../notes notes 'what is here'", 1);
  CHECK(base::contains(read(g.t / "err"), off));
}

TEST_CASE("tool: a new project waits for the user's AI, a key that lies about changes nothing") {
  Game g;
  const auto said = g.karkas("init ../fresh --lang python");
  CHECK_MESSAGE(base::contains(said, "next: karkas ai connect "), said);
  CHECK_FALSE_MESSAGE(base::contains(said, "karkas design"), said);
  const auto settings = read(g.t / "fresh/karkas.toml");
  CHECK_MESSAGE(base::contains(settings, "\nmode         = \"tool\""), settings);
  CHECK_FALSE_MESSAGE(base::contains(settings, "\n[models."), settings);
  const OwnAgents on;
  g.karkas("init ../own --lang python --ai deepseek");  // whoever names one wants Karkas's agents
  CHECK(base::contains(read(g.t / "own/karkas.toml"), "\"api\""));
}

TEST_CASE("tool: connecting a client says nothing of a model for Karkas's own agents") {
  Game g;
  const auto said = g.karkas("ai connect claude");
  CHECK(base::contains(read(g.root / ".mcp.json"), "karkas"));
  CHECK_FALSE_MESSAGE(base::contains(said, "added [models."), said);
}

TEST_CASE("tool: imported code that loses a call to the work is a stub, what its card named wrong before is not") {
  Game g;
  write(g.root / "blocks/old/block.ksl", "@block old\npurpose shows the points\nkind leaf\nthread any\nfiles lib/old.py\nfn show(items) -> None\ncall score:total\n");
  write(g.root / "lib/old.py", "from score import total\ndef show(items):\n    print(total(items))\n");
  g.karkas("snapshot before");
  CHECK(base::contains(g.karkas("done"), "DONE"));
  write(g.root / "lib/old.py", "def show(items):\n    pass  # comes later\n");
  const auto said = g.karkas("done", 1);
  CHECK_MESSAGE(base::contains(said, "[stub] old: D10 the card calls score:total, the code never does"), said);
  g.karkas("snapshot 'the stub is there before'");
  write(g.root / "lib/old.py", "def show(items):\n    return None\n");
  CHECK_FALSE(base::contains(g.karkas("done"), "[stub]"));
}

TEST_CASE("tool: a message, a stub, the gate, and the way back") {
  Game g;
  const auto chat = json{{"session_id", "c1"}, {"prompt", "make the points blue"}}.dump();
  CHECK(g.karkas("snapshot --hook", 0, chat).empty());  // what it says would go into the chat
  CHECK(g.karkas("done --hook", 0, chat).empty());
  const auto before = read(g.root / "blocks/app/app.py");
  write(g.root / "blocks/app/app.py", "print(3)  # total() comes later\n");
  CHECK(json::parse(g.karkas("done --hook", 0, chat))["decision"] == "block");
  const auto said = g.served({{"kk_done", {{"summary", "blue points"}}}})[2];
  CHECK_MESSAGE(said.starts_with("NOT DONE: 1 thing\n- [stub] app: "), said);
  CHECK(base::contains(json::parse(g.karkas("done --hook", 0, chat))["reason"].get<std::string>(), "[stub] app"));
  CHECK(base::contains(json::parse(g.karkas("done --hook", 0, chat))["systemMessage"].get<std::string>(), "[stub] app"));
  CHECK(base::contains(g.karkas("done", 1), "NOT DONE: 1 thing"));
  CHECK(json::parse(g.karkas("done --json", 1))["missing"][0]["kind"] == "stub");
  CHECK(base::contains(g.karkas("undo --list"), "make the points blue"));
  CHECK(base::contains(g.karkas("undo"), "back: blocks/app/app.py"));
  CHECK(read(g.root / "blocks/app/app.py") == before);
  const auto done = g.served({{"kk_done", {{"summary", "nothing after all"}}}, {"kk_now", json::object()}});
  CHECK_MESSAGE(done[2].starts_with("DONE\n"), done[2]);
  CHECK_MESSAGE(base::contains(done[3], "nothing after all"), done[3]);
  CHECK(g.karkas("done --hook", 0, chat).empty());
  // Outside of a project, and with nonsense: silence.
  CHECK(g.karkas("done --hook", 0, "nonsense").empty());
  CHECK(g.karkas("snapshot --hook", 0, "").empty());
}
#endif

TEST_CASE("tool: a block has an AI of its own: the others are told, and hand it the work (ADR 0131)") {
  Game g;
  const auto settings = read(g.root / "karkas.toml");
  // Claude Code as far as this is concerned: it says what it was told, and writes.
  write(g.t / "home/.local/bin/claude", "#!/bin/sh\necho \"$KARKAS_HANDED\" > who\necho \"SESSION=$CLAUDE_CODE_SESSION_ID$CLAUDE_CODE_MESSAGING_TOKEN\" > env\nprintf '%s\\n' \"$@\" > told\necho '# faster' >> blocks/score/score.py\necho 'the sum is faster now'\n");
  std::filesystem::permissions(g.t / "home/.local/bin/claude", std::filesystem::perms::owner_all);
  const test::Env home{"HOME", (g.t / "home").string()}, path{"PATH", (g.t / "home/.local/bin").string() + ":" + std::string(std::getenv("PATH"))};
  const auto view = [&] { return g.served({{"kk_view", {{"block", "score"}}}, {"kk_brief", {{"role", "worker"}, {"block", "score"}, {"task", "x"}}}}); };

  const auto before = view();
  for (const auto i : {2, 3}) CHECK_FALSE_MESSAGE(base::contains(before[i], "ITS AI"), before[i]);
  g.karkas("hand score 'count faster'", 1);
  CHECK(base::contains(read(g.t / "err"), "score has no AI of its own: do the work yourself"));

  write(g.root / "karkas.toml", settings + "[blocks]\nscore = \"claude:sonnet\"\n");
  const auto said = view();
  for (const auto i : {2, 3}) CHECK_MESSAGE(base::contains(said[i], "ITS AI: the user gave this block to Claude Code, model sonnet."), said[i]);
  CHECK(base::contains(said[2], "karkas hand score"));
  g.karkas("hand score 'count faster'", 1);
  CHECK(base::contains(read(g.t / "err"), "karkas ai connect claude"));
  g.karkas("ai connect claude");
  CHECK(base::contains(g.karkas("hand score 'count faster' --show"), "--model\nsonnet\n"));
  CHECK_FALSE(std::filesystem::exists(g.root / "told"));

  const auto done = g.karkas("hand score 'count faster'");
  CHECK(base::contains(done, "the sum is faster now"));
  CHECK(base::contains(done, "changed  blocks/score/score.py"));
  CHECK_FALSE(base::contains(done, "blocks/app"));
  const auto told = read(g.root / "told");
  CHECK(told.starts_with("-p\nThis is work on the block score"));  // never with what somebody else wrote: it could look like an option
  CHECK(base::contains(told, "\ncount faster\n"));
  CHECK(base::contains(told, "Change only the files of this block"));
  CHECK(read(g.root / "who") == "score\n");
  CHECK(base::contains(read(g.root / "env"), "SESSION=\n"));
  // One at a time: the way back of one would take the work of the other with it.
  {
    std::filesystem::create_directories(g.root / ".karkas");
    const base::FileLock other(g.root / ".karkas/hand.lock");
    REQUIRE(other.locked());
    g.karkas("hand score 'count faster'", 1);
    CHECK_MESSAGE(base::contains(read(g.t / "err"), "one after the other"), read(g.t / "err"));
  }
  // It is its block: it is not sent around, and it sends nobody.
  const test::Env inside{"KARKAS_HANDED", "score"};
  g.karkas("hand score 'count faster'", 1);
  g.karkas("undo " + done.substr(done.find("karkas undo ") + 12, 6));
  CHECK_FALSE(base::contains(read(g.root / "blocks/score/score.py"), "# faster"));
}

TEST_CASE("tool: what an AI does that got a block is a part of the work of who handed it on (ADR 0131)") {
  Game g;
  write(g.root / "karkas.toml", read(g.root / "karkas.toml") + "[blocks]\nscore = \"claude\"\n");
  // The real one calls its hook before the message and talks with the server; Codex gives a server nothing of its environment.
  const auto claude = g.t / "home/.local/bin/claude";
  const std::string karkas = std::string("'") + KK_KARKAS + "' ";
  write(claude, "#!/bin/sh\necho '{\"session_id\": \"c9\", \"prompt\": \"count faster\"}' | " + karkas + "snapshot --hook\nunset KARKAS_HANDED\n" +
                    R"(printf '%s\n' '{"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"codex"}}}' '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_view","arguments":{"block":"score"}}}' | )" +
                    karkas + "mcp > answers\necho '# faster' >> blocks/score/score.py\n");
  std::filesystem::permissions(claude, std::filesystem::perms::owner_all);
  const test::Env home{"HOME", (g.t / "home").string()}, path{"PATH", (g.t / "home/.local/bin").string() + ":" + std::string(std::getenv("PATH"))};
  g.karkas("ai connect claude");
  g.karkas("snapshot 'the task'");
  write(g.root / "blocks/app/block.ksl", read(g.root / "blocks/app/block.ksl") + "call score:nothing\n");
  const auto before = g.karkas("done", 1);
  REQUIRE_MESSAGE(base::contains(before, "NOT DONE"), before);
  g.karkas("hand score 'count faster'");
  CHECK(base::contains(read(g.root / "answers"), "counts points"));
  const auto after = g.karkas("done", 1);
  CHECK_MESSAGE(base::contains(after, "nothing"), after);
  CHECK(base::split(g.karkas("undo --list"), '\n').size() == 2);  // the task, and the one before the other AI
}

#ifndef _WIN32
TEST_CASE("tool: an AI that got a block ends with the terminal it was started in, and one that is not here is said so (ADR 0131)") {
  Game g;
  write(g.root / "karkas.toml", read(g.root / "karkas.toml") + "[blocks]\nscore = \"claude\"\n");
  const auto claude = g.t / "home/.local/bin/claude";
  write(claude, "#!/bin/sh\necho $$ > pid.tmp\nmv pid.tmp pid\nsleep 30\necho late > late\n");
  std::filesystem::permissions(claude, std::filesystem::perms::owner_all);
  const test::Env home{"HOME", (g.t / "home").string()}, path{"PATH", (g.t / "home/.local/bin").string() + ":" + std::string(std::getenv("PATH"))};
  g.karkas("ai connect claude");
  const auto gone = [&](const std::string& signal) {
    std::filesystem::remove(g.root / "pid");
    const auto said = g.karkas("hand score 'count faster' & k=$!; while [ ! -f pid ]; do sleep 0.05; done; kill -" + signal + " $k; wait $k; sleep 0.5; kill -0 $(cat pid) 2>/dev/null && echo alive || echo ended; true");
    return said;
  };
  CHECK(base::contains(gone("HUP"), "ended"));
  if (!base::find_in_path("setpriv").empty()) CHECK(base::contains(gone("KILL"), "ended"));
  CHECK_FALSE(std::filesystem::exists(g.root / "late"));

  std::filesystem::remove(claude);
  const test::Env bare{"PATH", "/usr/bin:/bin"};
  if (base::find_in_path("claude").empty()) {
    g.karkas("hand score 'count faster'", 1);
    CHECK_MESSAGE(base::contains(read(g.t / "err"), "was not found on this computer"), read(g.t / "err"));
  }
}
#endif

TEST_CASE("tool: a project with uncut code tells the AI how to work in it, another one does not (ADR 0124)") {
  Game g;
  CHECK_FALSE(base::contains(g.served({})[0], "kk_cut"));
  Game old;
  write(old.root / "lib/old.py", "def old():\n    return 1\n");
  write(old.root / "blocks/code/block.ksl", "@block code\npurpose the code as it was found\nkind leaf\nthread any\nfiles ./\nbox open\n");
  const auto said = old.served({{"kk_code", {{"block", "code"}}}});
  CHECK_MESSAGE(base::contains(said[0], "kk_cut the piece out first"), said[0]);
  CHECK(base::contains(said[0], "8. Subagents"));
  CHECK(base::contains(said[0], "9. Code nobody has cut"));  // each point has a number of its own
  CHECK(said[0].size() <= 2048);
  CHECK_MESSAGE(base::contains(said[1], "\"kk_cut\""), "the tool is offered");
  CHECK_MESSAGE(base::contains(said[2], "lib/"), said[2]);
}

// A folder nobody may read: where no block looked for it, the program says so instead of falling (T-0043).
TEST_CASE("the program says which folder it cannot read") {
  const Game g;
  const ClosedFolder own{g.root / ".karkas"};
  if (!own.works()) return;  // for root every folder is open
  g.karkas("check", 1);
  const auto said = read(g.t / "err");
  CHECK_MESSAGE(said.starts_with("karkas: "), said);
  CHECK_MESSAGE(base::contains(said, ".karkas"), said);
}
