#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/base/target_template.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/mcp/server.hpp"
#include "kk/project/model.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

struct McpFixture {
  test::FixtureCopy p{"wavkit"};
  std::unique_ptr<analysis::Index> idx;
  McpFixture() {
    auto i = analysis::Index::open(p.path());
    REQUIRE(i);
    idx = std::move(*i);
    project::TicketStore store(p.path());
    auto t = store.create(project::TicketKind::Bug, "human", "crackle after 10 s", {"contract stream.ring/no_drop FAIL"});
    REQUIRE(t);
    project::TrailEntry e;
    e.type = project::TrailEntry::Type::Level;
    e.level = 0;
    e.role = "orchestrator";
    e.attrs = {{"at", "root"}, {"suspect", "stream,dsp"}, {"pick", "stream"}, {"difficulty", "M"}, {"why", "frames dropped"}};
    REQUIRE(store.append(t->id, e));
  }
};

}  // namespace

TEST_CASE("mcp: golden JSON-RPC session") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  std::istringstream in(test::read(test::golden("mcp/session.in.jsonl")));
  std::ostringstream out;
  CHECK(server.serve(in, out) == 0);
  CHECK_MESSAGE(test::matches_golden("mcp/session.out.jsonl", out.str()), out.str());
}

TEST_CASE("mcp: protocol details") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  auto init = server.handle(R"({"jsonrpc":"2.0","id":"a","method":"initialize","params":{"protocolVersion":"2024-11-05"}})");
  REQUIRE(init);
  auto j = json::parse(*init);
  CHECK(j["id"] == "a");
  CHECK(j["result"]["protocolVersion"] == "2024-11-05");
  CHECK(j["result"]["capabilities"].contains("tools"));
  CHECK(j["result"]["serverInfo"]["name"] == "karkas");
  // Notifications get no answer.
  CHECK_FALSE(server.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
  CHECK_FALSE(server.handle(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":1}})"));
  // tools/list uses inputSchema (MCP), not input_schema (Claude API).
  auto list = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})"));
  CHECK(list["result"]["tools"].size() == 20);
  // The instructions tell a fresh agent the method and where to read it.
  CHECK(j["result"]["instructions"].get<std::string>().find("kk_guide") != std::string::npos);
  for (const auto& t : list["result"]["tools"]) {
    CHECK(t.contains("inputSchema"));
    CHECK_FALSE(t.contains("input_schema"));
    CHECK(t["inputSchema"]["type"] == "object");
  }
  // Invalid request.
  auto bad = json::parse(*server.handle(R"({"id":3,"method":"ping"})"));
  CHECK(bad["error"]["code"] == -32600);
}

TEST_CASE("mcp: initialize tells the server which client it serves, before the instructions are made (ADR 0056)") {
  McpFixture f;
  mcp::ServerOptions o;
  std::vector<std::string> seen;
  o.on_initialize = [&](const std::string& name) { seen.push_back(name); };
  o.instructions = [&] { return seen.empty() ? std::string("none") : "client " + seen.back(); };
  mcp::Server server(*f.idx, o);
  auto init = server.handle(
      R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"cursor-vscode","version":"1.0.0"}}})");
  REQUIRE(init);
  CHECK(json::parse(*init)["result"]["instructions"] == "client cursor-vscode");
  // No clientInfo, or a name that is not text: the client is unknown ("").
  REQUIRE(server.handle(R"({"jsonrpc":"2.0","id":2,"method":"initialize","params":{"clientInfo":{"name":7}}})"));
  REQUIRE(server.handle(R"({"jsonrpc":"2.0","id":3,"method":"initialize","params":{}})"));
  CHECK(seen == std::vector<std::string>{"cursor-vscode", "", ""});
}

TEST_CASE("mcp: kk_pins is offered when wired and reads the pins of a block (ADR 0059)") {
  McpFixture f;
  mcp::Server plain(*f.idx, {});
  CHECK(plain.tools_json().find("kk_pins") == std::string::npos);
  mcp::ServerOptions o;
  o.pins = [](const std::string& block) { return "pins of " + block; };
  mcp::Server server(*f.idx, o);
  CHECK(server.tools_json().find("kk_pins") != std::string::npos);
  auto r = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_pins","arguments":{"block":"dsp.echo"}}})"));
  CHECK(r["result"]["content"][0]["text"] == "pins of dsp.echo");
}

TEST_CASE("mcp: the formulas of the parts are offered when wired (ADR 0095)") {
  McpFixture f;
  CHECK(mcp::Server(*f.idx, {}).tools_json().find("kk_spec_") == std::string::npos);
  mcp::ServerOptions o;
  o.spec_search = [](const std::string& task, int top, const std::string&) -> Result<std::string> { return task + " top " + std::to_string(top); };
  o.spec_card = [](const std::string& what) -> Result<std::string> { return "card of " + what; };
  o.spec_slice = [](const std::string& part, int budget) -> Result<std::string> { return part + " in " + std::to_string(budget); };
  o.spec_mark = [](const std::string& part, const std::string& formula) -> Result<std::string> {
    if (part == "none") return fail("formula", "nothing was written");
    return part + " " + formula;
  };
  mcp::Server server(*f.idx, o);
  for (const auto* name : {"kk_spec_search", "kk_spec_card", "kk_spec_slice", "kk_spec_mark"}) CHECK(server.tools_json().find(name) != std::string::npos);
  auto call = [&](const char* name, const char* args) {
    const auto r = json::parse(*server.handle(std::string(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")") + name + R"(","arguments":)" + args + "}}"));
    return std::pair(r["result"]["content"][0]["text"].get<std::string>(), r["result"]["isError"].get<bool>());
  };
  CHECK(call("kk_spec_search", R"js({"task":"add: parses(x, y)"})js").first == "add: parses(x, y) top 12");
  CHECK(call("kk_spec_search", R"({"task":"t","top":3})").first == "t top 3");
  CHECK(call("kk_spec_card", R"({"what":"lib.fse:table"})").first == "card of lib.fse:table");
  CHECK(call("kk_spec_card", "{}").first == "card of ");
  CHECK(call("kk_spec_slice", R"({"part":"lib.fse:table"})").first == "lib.fse:table in 0");
  CHECK(call("kk_spec_mark", R"({"part":"lib.fse:table","formula":{"holds":["G1"]}})").first == R"(lib.fse:table {"holds":["G1"]})");
  CHECK(call("kk_spec_mark", R"({"part":"lib.fse:table","formula":"{\"holds\":[\"G1\"]}"})").first == R"(lib.fse:table {"holds":["G1"]})");
  CHECK(call("kk_spec_mark", R"({"part":"none","formula":{}})").second);
  // The syntax of the formulas is told only where there are some.
  CHECK(call("kk_ksl_reference", "{}").first.find("give <part>.G<n>") != std::string::npos);
  mcp::Server plain(*f.idx, {});
  CHECK(plain.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_ksl_reference","arguments":{}}})")->find("give <part>.G<n>") == std::string::npos);
}

TEST_CASE("mcp: the shop is offered where a node can be taken, and what it is asked for is a change that waits (ADR 0096)") {
  test::TempDir d{"shop"};
  test::write(d / "project.ksl", "@project prices\nlang    python\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  auto idx = analysis::Index::open(d.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  const auto listed = [&](mcp::ServerOptions o) { return base::contains(mcp::Server(**idx, std::move(o)).tools_json(), "kk_shop"); };
  CHECK_FALSE(listed({}));
  mcp::ServerOptions o;
  o.shop = true;
  CHECK(listed(o));
  mcp::Server server(**idx, o);
  int n = 0;
  const auto call = [&](const json& args) {
    const auto r = json::parse(*server.handle(json{{"jsonrpc", "2.0"}, {"id", ++n}, {"method", "tools/call"}, {"params", {{"name", "kk_shop"}, {"arguments", args}}}}.dump()));
    return r["result"]["content"][0]["text"].get<std::string>();
  };
  CHECK(base::contains(call(json::object()), "reliability\n"));
  CHECK(base::contains(call({{"words", "sign in"}}), "login"));
  CHECK(base::contains(call({{"functions", {"put(key, value)", "get(key)"}}, {"gives", "there are never more entries than the limit"}}), "has there are never more entries than the limit: cache.G4"));
  const auto kept = call({{"topic", "data"}, {"language", "python"}, {"base", "sqlite"}});
  CHECK(base::contains(kept, "cache"));
  CHECK_FALSE(base::contains(kept, "login"));
  CHECK(base::contains(call({{"node", "cache"}}), "functions: get(key) -> value"));
  CHECK(base::contains(call({{"about", "camera_2d"}}), "## What it does not do"));
  CHECK(base::contains(call({{"about", "camera_2d"}, {"language", "python"}}), "from camera_2d import Camera2D"));
  CHECK(base::contains(call({{"join", {"point_up", "camera_2d.update.player"}}}), "point_up -> point_down: coordinates.flip_y(place, height) -> place"));
  CHECK(base::contains(call({{"needs", {"passwords.G1"}}}), "passwords: 1 block"));
  CHECK(base::contains(call({{"needs", "passwords.G1"}}), "passwords: 1 block"));  // one, not in a list
  CHECK(base::contains(call({{"take", {"cash"}}}), "there is no node 'cash'"));
  const auto taken = call({{"take", "cache, retry"}, {"users", "app"}});
  CHECK_MESSAGE(base::contains(taken, "proposed C-0001: cache, retry"), taken);
  CHECK_MESSAGE(base::contains(taken, "ask the user"), taken);
  CHECK(base::contains(test::read(d / ".karkas/changes/C-0001.ksl"), "+ call    retry:"));
  CHECK_FALSE(std::filesystem::exists(d / "blocks/cache"));
}

TEST_CASE("mcp: the library is brought up to date before the shop answers, and the answer says how it stands (ADR 0118)") {
  test::TempDir d{"shop"};
  test::write(d / "project.ksl", "@project prices\nlang    python\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  const auto store = d / "library";
  const test::Env there("KARKAS_LIBRARY", store.string());
  auto idx = analysis::Index::open(d.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  mcp::ServerOptions o;
  o.shop = true;
  std::string said = "nobody is signed in to the library";
  bool brings = false;
  o.library = [&] {
    std::filesystem::create_directories(store / "blocks");
    if (brings) std::filesystem::copy(KK_SOURCE_DIR "/templates/shop/login", store / "blocks/login", std::filesystem::copy_options::recursive);
    return std::exchange(said, "the library is up to date");
  };
  mcp::Server server(**idx, o);
  const auto call = [&](const json& args) {
    const auto r = json::parse(*server.handle(json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_shop"}, {"arguments", args}}}}.dump()));
    return r["result"]["content"][0]["text"].get<std::string>();
  };
  const auto none = call({{"words", "sign in"}});
  CHECK_MESSAGE(base::contains(none, "no ready blocks lie on this computer"), none);
  CHECK_MESSAGE(base::contains(none, "nobody is signed in to the library"), none);
  brings = true;
  const auto found = call({{"words", "sign in"}});
  CHECK_MESSAGE(base::contains(found, "login"), found);
  CHECK_MESSAGE(found.ends_with("the library is up to date\n"), found);
}

TEST_CASE("mcp: a number or a flag written as text is read, what is none is taken as not given") {
  McpFixture f;
  mcp::ServerOptions o;
  o.spec_search = [](const std::string& task, int top, const std::string& why) -> Result<std::string> { return task + " top " + std::to_string(top) + " why " + why; };
  o.spec_slice = [](const std::string& part, int budget) -> Result<std::string> { return part + " in " + std::to_string(budget); };
  mcp::Server server(*f.idx, o);
  auto call = [&](const char* name, const char* args) {
    const auto r = json::parse(*server.handle(std::string(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")") + name + R"(","arguments":)" + args + "}}"));
    REQUIRE_MESSAGE(r.contains("result"), r.dump());
    return r["result"]["content"][0]["text"].get<std::string>();
  };
  CHECK(call("kk_view", R"({"block":"dsp.gain","level":"L2"})") == call("kk_view", R"({"block":"dsp.gain","level":2})"));
  CHECK(call("kk_view", R"({"block":"dsp.gain","level":"1"})") == call("kk_view", R"({"block":"dsp.gain","level":1})"));
  CHECK(call("kk_view", R"({"block":"dsp.gain","level":2,"use":"true"})") == call("kk_view", R"({"block":"dsp.gain","level":2,"use":true})"));
  CHECK(call("kk_view", R"({"block":"dsp.gain","level":null,"use":"no"})") == call("kk_view", R"({"block":"dsp.gain"})"));
  CHECK(call("kk_spec_search", R"({"task":"t","top":"3","why":"io.wav"})") == "t top 3 why io.wav");
  CHECK(call("kk_spec_search", R"({"task":"t","top":"many"})") == "t top 12 why ");
  CHECK(call("kk_spec_slice", R"({"part":"p","budget":"2000 tokens"})") == "p in 2000");
  CHECK(call("kk_spec_slice", R"({"part":"p","budget":1500.0})") == "p in 1500");
}

TEST_CASE("mcp: a server that offers only the tools it was told answers no other") {
  McpFixture f;
  mcp::ServerOptions o;
  o.spec_search = [](const std::string& task, int, const std::string&) -> Result<std::string> { return task; };
  o.only_tools = {"kk_spec_search", "kk_neighbors"};
  mcp::Server server(*f.idx, o);
  const auto list = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"))["result"]["tools"];
  REQUIRE(list.size() == 2);
  auto call = [&](const char* name, const char* args) { return *server.handle(std::string(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")") + name + R"(","arguments":)" + args + "}}"); };
  CHECK(call("kk_code", R"({"block":"dsp"})").find("unknown tool: kk_code") != std::string::npos);
  CHECK(json::parse(call("kk_neighbors", R"({"block":"dsp"})"))["result"]["isError"] == false);
}

TEST_CASE("mcp: kk_run_tests is offered only with a runner") {
  McpFixture f;
  mcp::ServerOptions o;
  o.run_tests = [](const std::string& b) { return "tests " + b + " contract 3/3\n"; };
  mcp::Server server(*f.idx, o);
  auto list = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
  CHECK(list["result"]["tools"].size() == 21);
  auto r = json::parse(*server.handle(
      R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"kk_run_tests","arguments":{"block":"dsp"}}})"));
  CHECK(r["result"]["content"][0]["text"] == "tests dsp contract 3/3\n");
  CHECK(r["result"]["isError"] == false);
}

TEST_CASE("mcp: kk_done is offered when wired and passes the summary and the question (ADR 0123)") {
  McpFixture f;
  const auto call = [](mcp::Server& server, const std::string& args) {
    return json::parse(*server.handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"kk_done","arguments":)" + args + "}}"));
  };
  mcp::Server without(*f.idx, {});
  CHECK_FALSE(base::contains(without.tools_json(), "kk_done"));
  CHECK(call(without, "{}").contains("error"));
  mcp::ServerOptions o;
  o.done = [](const std::string& summary, const std::string& ask) -> kk::Result<std::string> {
    if (summary == "broken") return kk::fail("done", "no project");
    return summary + "|" + ask;
  };
  mcp::Server server(*f.idx, o);
  CHECK(base::contains(server.tools_json(), "\"kk_done\""));
  CHECK(call(server, R"({"summary":"the shop"})")["result"]["content"][0]["text"] == "the shop|");
  CHECK(call(server, R"({"ask":"blue or red?"})")["result"]["content"][0]["text"] == "|blue or red?");
  CHECK(call(server, R"({"summary":"broken"})")["result"]["isError"] == true);
}

TEST_CASE("mcp: kk_cut is offered when wired, files may come as a list or as one text (ADR 0124)") {
  McpFixture f;
  mcp::Server without(*f.idx, {});
  CHECK_FALSE(base::contains(without.tools_json(), "kk_cut"));
  mcp::ServerOptions o;
  o.cut = [](const std::vector<std::string>& what, const std::string& id, const std::string& purpose) -> kk::Result<std::string> {
    if (what.empty()) return kk::fail("cut", "name the files");
    return base::join(what, "+") + "|" + id + "|" + purpose;
  };
  mcp::Server server(*f.idx, o);
  CHECK(base::contains(server.tools_json(), "\"kk_cut\""));
  const auto call = [&](const std::string& args) {
    return json::parse(*server.handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"kk_cut","arguments":)" + args + "}}"))["result"];
  };
  CHECK(call(R"({"what":["a b.c","f"],"id":"x","purpose":"y z"})")["content"][0]["text"] == "a b.c+f|x|y z");
  CHECK(call(R"({"what":"a.c,b.c"})")["content"][0]["text"] == "a.c+b.c||");
  CHECK(call("{}")["isError"] == true);
}

TEST_CASE("mcp: the guide, the KSL reference and the write side") {
  McpFixture f;
  mcp::ServerOptions o;
  std::string got_reason, got_diff;
  o.check = [] { return std::string("check: 9 blocks, 0 errors, 0 warnings\n"); };
  o.propose_change = [&](const std::string& reason, const std::string& diff, const std::string&) -> kk::Result<std::string> {
    got_reason = reason;
    got_diff = diff;
    if (diff.find("nowhere") != std::string::npos) return kk::fail("change", "the change breaks the schema checks");
    return std::string("proposed C-0001");
  };
  o.changes = [](const std::string& id) -> kk::Result<std::string> { return id.empty() ? "C-0001  pending" : "@change " + id; };
  mcp::Server server(*f.idx, o);
  auto call = [&](const std::string& name, const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", name}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  auto list = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
  CHECK(list["result"]["tools"].size() == 23);
  auto guide = call("kk_guide", json::object());
  CHECK(guide["content"][0]["text"].get<std::string>().find("Schema first") != std::string::npos);
  auto ref = call("kk_ksl_reference", json::object());
  auto ref_text = ref["content"][0]["text"].get<std::string>();
  CHECK(ref_text.find("Change diff lines") != std::string::npos);
  CHECK(ref_text.find("+ @block world.pickups") != std::string::npos);
  CHECK(call("kk_check", json::object())["content"][0]["text"] == "check: 9 blocks, 0 errors, 0 warnings\n");
  auto ok = call("kk_propose_change", {{"reason", "reverb"}, {"diff", "+ @block dsp.reverb"}});
  CHECK(ok["isError"] == false);
  CHECK(got_reason == "reverb");
  CHECK(got_diff == "+ @block dsp.reverb");
  auto bad = call("kk_propose_change", {{"reason", "x"}, {"diff", "+ call nowhere:x"}});
  CHECK(bad["isError"] == true);
  CHECK(call("kk_changes", json::object())["content"][0]["text"] == "C-0001  pending");
  CHECK(call("kk_changes", {{"id", "C-0001"}})["content"][0]["text"] == "@change C-0001");
}

TEST_CASE("mcp: a text that is no UTF-8 is an answer with signs in the place of what nobody can read") {
  McpFixture f;
  mcp::ServerOptions o;
  o.model_for = [](const std::string& block, const std::string&) -> kk::Result<std::string> {
    if (block == "bad") return kk::fail("model", "no \xF3\xEC here");
    return std::string("# \xF1\xF3\xEC\ndef total():\n");
  };
  mcp::Server server(*f.idx, o);
  for (const char* block : {"good", "bad"}) {
    const json req = {{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"}, {"params", {{"name", "kk_model_for"}, {"arguments", {{"block", block}}}}}};
    const auto out = json::parse(*server.handle(req.dump()));
    INFO(out.dump());
    REQUIRE(out.contains("result"));
    CHECK(base::contains(out["result"]["content"][0]["text"].get<std::string>(), std::string(block) == "bad" ? " here" : "\ndef total():\n"));
  }
}

TEST_CASE("mcp: kk_model_for is offered when wired and passes block and role") {
  McpFixture f;
  mcp::ServerOptions o;
  std::string got;
  o.model_for = [&](const std::string& block, const std::string& role) -> kk::Result<std::string> {
    got = block + "/" + role;
    if (block == "nowhere") return kk::fail("model", "no block nowhere");
    return std::string("tier cheap\n");
  };
  mcp::Server server(*f.idx, o);
  auto list = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
  CHECK(list["result"]["tools"].size() == 21);
  auto call = [&](const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"}, {"params", {{"name", "kk_model_for"}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  auto r = call({{"block", "stream.ring"}, {"role", "tester"}});
  CHECK(r["isError"] == false);
  CHECK(r["content"][0]["text"] == "tier cheap\n");
  CHECK(got == "stream.ring/tester");
  CHECK(call(json::object())["isError"] == false);
  CHECK(got == "/");
  CHECK(call({{"block", "nowhere"}})["isError"] == true);
}

TEST_CASE("mcp: kk_view carries the model line of the block when wired") {
  McpFixture f;
  mcp::ServerOptions o;
  o.model_hint = [](const std::string& block) { return "model: tier cheap -> subagent karkas-cheap for " + block + "\n"; };
  mcp::Server server(*f.idx, o);
  auto r = json::parse(*server.handle(
      R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_view","arguments":{"block":"stream.ring"}}})"));
  auto text = r["result"]["content"][0]["text"].get<std::string>();
  CHECK(text.ends_with("model: tier cheap -> subagent karkas-cheap for stream.ring\n"));
  CHECK(base::contains(text, "stream.ring"));
}

TEST_CASE("mcp: kk_locate answers with ranked blocks") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  auto r = json::parse(*server.handle(
      R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_locate","arguments":{"text":"ring buffer drops frames"}}})"));
  CHECK(r["result"]["isError"] == false);
  CHECK(base::contains(r["result"]["content"][0]["text"].get<std::string>(), "1. stream.ring"));
}

TEST_CASE("mcp: kk_removal_impact is a dry run of removing a block or a link (ADR 0053)") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  auto call = [&](const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_removal_impact"}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  auto block = call({{"target", "dsp.gain"}});
  CHECK(block["isError"] == false);
  auto text = block["content"][0]["text"].get<std::string>();
  CHECK(text.starts_with("@impact remove dsp.gain (dry run: nothing is changed)\n"));
  CHECK(base::contains(text, "  - @block dsp.gain\n"));
  auto link = call({{"target", "dsp.chain->dsp.gain"}, {"kind", "call"}});
  CHECK(base::contains(link["content"][0]["text"].get<std::string>(), "links removed 1:"));
  auto none = call({{"target", "dsp.gain->dsp.chain"}});
  CHECK(none["isError"] == true);
}

TEST_CASE("mcp: kk_note_bug records a bug found on the way as an open ticket") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  auto call = [&](const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_note_bug"}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  auto r = call({{"summary", "echo feedback is not clamped to 0.99"},
                 {"where", "blocks/dsp/echo/impl/echo.cpp:24"},
                 {"evidence", "feedback_ = feedback; spec says values above are clamped"}});
  CHECK(r["isError"] == false);
  auto text = r["content"][0]["text"].get<std::string>();
  CHECK(text.starts_with("noted T-0002"));  // the fixture already holds T-0001
  project::TicketStore store(f.p.path());
  auto t = store.load("T-0002");
  REQUIRE(t);
  CHECK(t->kind.value == "bug");
  CHECK(t->origin.value == "agent");
  CHECK(t->status.value == "open");
  CHECK(t->symptom.value == "echo feedback is not clamped to 0.99");
  REQUIRE(t->facts.size() == 3);
  CHECK(t->facts[0].text == "found at blocks/dsp/echo/impl/echo.cpp:24");
  CHECK(t->facts[2].text == "block dsp.echo");
  CHECK(call({{"summary", "  "}})["isError"] == true);
}

TEST_CASE("mcp: kk_note_bug answers with the open ticket of the block instead of a duplicate") {
  McpFixture f;  // holds T-0001, a bug about stream.ring
  mcp::Server server(*f.idx, {});
  auto call = [&](const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_note_bug"}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  auto r = call({{"summary", "ring buffer loses frames at wraparound"}, {"where", "blocks/stream/ring/impl/ring.cpp:30"}});
  CHECK(r["isError"] == false);
  CHECK(r["content"][0]["text"].get<std::string>().starts_with("already noted as T-0001"));
  CHECK_FALSE(project::TicketStore(f.p.path()).load("T-0002"));
  auto again = call({{"summary", "fill() can exceed capacity"}, {"where", "stream.ring"}, {"distinct", true}});
  CHECK(again["content"][0]["text"].get<std::string>().starts_with("noted T-0002"));
  // Two open tickets in the block: the answer names both, so a repeat of the second is recognised.
  auto third = call({{"summary", "fill() can exceed capacity"}, {"where", "blocks/stream/ring/impl/ring.cpp:12"}});
  CHECK(third["content"][0]["text"].get<std::string>().starts_with(
      "already noted in stream.ring: T-0001 (crackle after 10 s); T-0002 (fill() can exceed capacity)."));
  CHECK_FALSE(project::TicketStore(f.p.path()).load("T-0003"));
}

TEST_CASE("mcp: what is left of a bug is no bug of its own, it goes back to its ticket (ADR 0100)") {
  McpFixture f;  // holds T-0001, a bug about stream.ring
  mcp::ServerOptions o;
  mcp::Server alone(*f.idx, o);
  o.run_ticket = [](const std::string&, bool, const std::string&, const std::string&) -> kk::Result<std::string> { return std::string("runs again"); };
  mcp::Server with_agents(*f.idx, o);
  auto call = [&](mcp::Server& server, const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_note_bug"}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"]["content"][0]["text"].get<std::string>();
  };
  json rest = {{"summary", "the crackle of T-0001 is possible there still"}, {"where", "blocks/dsp/echo/impl/echo.cpp:24"}};
  const auto back = call(with_agents, rest);
  CHECK_MESSAGE(base::contains(back, "T-0001"), back);
  CHECK_MESSAGE(base::contains(back, "kk_ticket_run"), back);
  CHECK_FALSE(project::TicketStore(f.p.path()).load("T-0002"));
  const auto here = call(alone, rest);
  CHECK_MESSAGE(base::contains(here, "repair this too"), here);
  CHECK_FALSE_MESSAGE(base::contains(here, "kk_ticket_run"), here);  // not offered there
  // The evidence may name it as well.
  CHECK_FALSE(call(alone, {{"summary", "the output clicks"}, {"where", "dsp.echo"}, {"evidence", "the same cause as T-0001"}}).starts_with("noted"));
  rest["distinct"] = true;
  CHECK(call(with_agents, rest).starts_with("noted T-0002"));
  // A ticket that is not there, or is about no bug, says nothing.
  CHECK(call(alone, {{"summary", "as in T-0400, the gain is ignored"}, {"where", "dsp.gain"}}).starts_with("noted T-0003"));
  REQUIRE(project::TicketStore(f.p.path()).create(project::TicketKind::Feature, "human", "a gain knob", {}));
  CHECK(call(alone, {{"summary", "found while T-0004 was built: the mix clips"}, {"where", "mix"}}).starts_with("noted T-0005"));
}

TEST_CASE("mcp: the instructions and the descriptions of the tools are as short as every client reads them (ADR 0100)") {
  // Claude Code before 2.1.296 cut both at 2,048 characters, and nobody saw it.
  constexpr std::size_t kRead = 2048;
  for (const char* file : {"prompts/mcp_instructions.txt", "prompts/mcp_instructions_agents.txt", "prompts/mcp_instructions_tool.txt"}) {
    const auto text = base::templates::get(file);
    REQUIRE_MESSAGE(text, file);
    CHECK_MESSAGE(text->size() <= kRead, file);
  }
  McpFixture f;
  mcp::ServerOptions o;
  o.run_ticket = [](const std::string&, bool, const std::string&, const std::string&) -> kk::Result<std::string> { return std::string(); };
  o.run_tests = [](const std::string&) { return std::string(); };
  mcp::Server server(*f.idx, o);
  const auto listed = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
  for (const auto& t : listed["result"]["tools"]) CHECK_MESSAGE(t["description"].get<std::string>().size() <= kRead, t["name"].get<std::string>());
}

TEST_CASE("mcp: in mode mcp the client may check what the agents did, and says what is not done (ADR 0100)") {
  const std::string text(base::templates::get("prompts/mcp_instructions_agents.txt").value_or(""));
  CHECK_FALSE_MESSAGE(base::contains(text, "Do not read the project's code"), text);
  CHECK_FALSE_MESSAGE(base::contains(text, "build, test or edit after it"), text);
  CHECK_MESSAGE(base::contains(text, "read, build, run and test what you need"), text);
  CHECK_MESSAGE(base::contains(text, "kk_ticket_run(id, note)"), text);
  for (const char* guide : {"karkas_guide.md", "karkas_guide_full.md"}) {
    const auto g = base::target_template(guide);
    REQUIRE(g);
    CHECK_MESSAGE(base::contains(*g, "somebody else"), guide);  // than its author tries to break a repair
  }
  // What is said of the agents is added where there are some (docs/adr/0128).
  const auto agents = base::target_template("karkas_guide_agents.md");
  REQUIRE(agents);
  CHECK_FALSE(base::contains(*agents, "Do not change the project with your own tools"));
  CHECK(base::contains(*agents, "you answer for what you report"));
  McpFixture f;
  const auto guide = [&](mcp::ServerOptions o) {
    mcp::Server server(*f.idx, std::move(o));
    return json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_guide","arguments":{}}})"))["result"]["content"][0]["text"].get<std::string>();
  };
  CHECK_FALSE(base::contains(guide({}), "you answer for what you report"));
  mcp::ServerOptions with;
  with.model_for = [](const std::string&, const std::string&) -> Result<std::string> { return std::string(); };
  CHECK(base::contains(guide(std::move(with)), "you answer for what you report"));
}

TEST_CASE("mcp: kk_note_bug without a known block still records the bug") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  auto call = [&](const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_note_bug"}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  auto r = call({{"summary", "the output sounds wrong"}, {"where", "somewhere in the pipeline"}});
  CHECK(r["content"][0]["text"].get<std::string>().starts_with("noted T-0002"));
}

TEST_CASE("mcp: a request limited to a block, a message about a ticket, the prototype (ADR 0034, 0035)") {
  McpFixture f;
  mcp::ServerOptions o;
  std::string got;
  o.start_ticket = [&](const std::string& kind, const std::string& text, const std::vector<std::string>& facts,
                       const std::string& block, const std::string& agent) -> kk::Result<std::string> {
    got = kind + "|" + text + "|" + std::to_string(facts.size()) + "|" + block + "|" + agent;
    return std::string("created T-0002");
  };
  o.run_ticket = [&](const std::string& id, bool force, const std::string& note, const std::string& agent) -> kk::Result<std::string> {
    got = id + "|" + (force ? "force" : "") + "|" + note + "|" + agent;
    return std::string("runs again");
  };
  o.prototype = [&](const std::string& action, const std::string& sketch) -> kk::Result<std::string> {
    got = action + "|" + sketch;
    if (action == "send") return kk::fail("prototype", "no prototype");
    return std::string("ok");
  };
  mcp::Server server(*f.idx, o);
  auto list = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
  json schema;
  for (const auto& t : list["result"]["tools"]) {
    if (t["name"] == "kk_task") schema = t["inputSchema"];
  }
  CHECK(schema["properties"].contains("block"));
  auto call = [&](const std::string& name, const json& args) {
    json req = {{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"}, {"params", {{"name", name}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"];
  };
  CHECK(call("kk_task", {{"text", "add reset"}, {"block", "stream.ring"}})["isError"] == false);
  CHECK(got == "feature|add reset|0|stream.ring|");
  CHECK(call("kk_task", {{"text", "cover the overrun"}, {"block", "stream.ring, dsp"}, {"agent", "tester"}})["isError"] == false);
  CHECK(got == "feature|cover the overrun|0|stream.ring, dsp|tester");
  CHECK(call("kk_debug", {{"text", "drops"}, {"facts", {"fill=0"}}})["isError"] == false);
  CHECK(got == "bug|drops|1||");
  CHECK(call("kk_ticket_run", {{"id", "T-0001"}, {"note", "also on seek"}})["isError"] == false);
  CHECK(got == "T-0001||also on seek|");
  auto set = call("kk_prototype", {{"action", "set"}, {"idea", "player"}, {"blocks", {{{"name", "io"}}}}});
  CHECK(set["isError"] == false);
  auto sent = json::parse(got.substr(got.find('|') + 1));
  CHECK(got.starts_with("set|"));
  CHECK(sent["idea"] == "player");
  CHECK(sent["blocks"][0]["name"] == "io");
  CHECK_FALSE(sent.contains("action"));
  CHECK(call("kk_prototype", {{"action", "send"}})["isError"] == true);
}

TEST_CASE("mcp: serve joins in-flight kk_agent_next on EOF via on_stop and only parses true async agent calls") {
  McpFixture f;
  std::atomic<bool> stop_flag{false};
  std::atomic<bool> next_started{false};
  std::atomic<bool> next_finished{false};
  std::thread::id check_tid;
  const auto main_tid = std::this_thread::get_id();

  mcp::ServerOptions o;
  o.on_stop = [&] { stop_flag.store(true, std::memory_order_release); };
  o.check = [&] {
    check_tid = std::this_thread::get_id();
    return std::string("ok\n");
  };
  o.agent_next = [&](const std::string&, int, bool, const std::string&, const std::vector<std::string>&) {
    next_started.store(true, std::memory_order_release);
    while (!stop_flag.load(std::memory_order_acquire)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    next_finished.store(true, std::memory_order_release);
    return std::string("no waiting turn\n");
  };

  std::string output;
  {
    // Include a non-async calls whose strings mention "kk_agent_next" to verify JSON method/name check.
    std::istringstream in(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_agent_next","arguments":{"wait_s":30}}})" "\n"
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"kk_check","arguments":{"note":"kk_agent_next"}}})" "\n");
    std::ostringstream out;
    mcp::Server server(*f.idx, o);
    CHECK(server.serve(in, out) == 0);
    // By the time serve() returns, on_stop must have fired and the async worker must have finished & joined.
    CHECK(stop_flag.load());
    CHECK(next_started.load());
    CHECK(next_finished.load());
    CHECK(check_tid == main_tid);
    output = out.str();
  }
  std::vector<std::string> lines;
  for (const auto& l : base::split(output, '\n')) {
    if (!base::trim(l).empty()) lines.push_back(l);
  }
  REQUIRE(lines.size() == 2);
  bool saw_1 = false, saw_2 = false;
  for (const auto& l : lines) {
    auto j = json::parse(l);
    if (j["id"] == 1) saw_1 = (j["result"]["content"][0]["text"] == "no waiting turn\n");
    if (j["id"] == 2) saw_2 = (j["result"]["content"][0]["text"] == "ok\n");
  }
  CHECK(saw_1);
  CHECK(saw_2);
}

TEST_CASE("mcp: kk_now tells where the work stands and takes the lines only its client knows (ADR 0087)") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  auto call = [&](const json& args) {
    auto r = json::parse(*server.handle(
        json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "kk_now"}, {"arguments", args}}}}.dump()));
    return std::pair{r["result"]["content"][0]["text"].get<std::string>(), r["result"].value("isError", false)};
  };
  auto first = call(json::object());
  CHECK(first.first.starts_with("@now wavkit\n"));
  CHECK(base::contains(first.first, "ticket  T-0001 open bug"));
  // A line costs a short answer, not the digest again.
  auto noted = call({{"decided", "no resampling"}, {"tried", "a bigger ring: still crackles"}, {"next", "stream.pump: count the frames"}});
  CHECK_FALSE(noted.second);
  CHECK(noted.first == "noted\n");
  auto now = call(json::object()).first;
  CHECK(base::contains(now, "decided no resampling\n"));
  CHECK(base::contains(now, "tried   a bigger ring: still crackles\n"));
  CHECK(base::contains(now, "next    stream.pump: count the frames\n"));
  // The end of a task is the border where the chat may be cleared.
  auto done = call({{"done", "the crackle"}}).first;
  CHECK(base::contains(done, "/clear"));
  CHECK_FALSE(base::contains(call(json::object()).first, "a bigger ring"));
  CHECK(call({{"tried", "  "}}).second);
}

TEST_CASE("mcp: kk_code gives one function, kk_drift of the whole project is short (ADR 0088)") {
  McpFixture f;
  mcp::Server server(*f.idx, {});
  test::write(f.p / "blocks/stream/ring/impl/extra.cpp", "int helper(int a) {\n  return a;\n}\n");
  auto call = [&](const std::string& name, const json& args) {
    auto r = json::parse(*server.handle(
        json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", name}, {"arguments", args}}}}.dump()));
    return std::pair{r["result"]["content"][0]["text"].get<std::string>(), r["result"].value("isError", false)};
  };
  CHECK(call("kk_code", {{"block", "stream.ring"}, {"name", "helper"}}).first ==
        "blocks/stream/ring/impl/extra.cpp:1-3\nint helper(int a) {\n  return a;\n}\n");
  CHECK(call("kk_code", {{"block", "stream.ring"}, {"name", "no_such"}}).second);
  // Forty notes without a purpose of their own: counted with examples, all of them only for a block.
  for (int i = 0; i < 40; ++i) test::write(f.p / ("stray/s" + std::to_string(i) + ".cpp"), "int s" + std::to_string(i) + ";\n");
  const auto all = call("kk_drift", json::object()).first;
  CHECK_MESSAGE(std::count(all.begin(), all.end(), '\n') < 20, all);
}

#include "kk/base/paths.hpp"
TEST_CASE("mcp: a turn that names a picture of the designer carries it as an image (ADR 0093)") {
  McpFixture f;
  const auto shot = f.p.path() / ".karkas" / "design" / "T-0001" / "1-1-390x844.png";
  REQUIRE(base::write_file(shot, std::string("\x89PNG\r\n\x1a\n", 8)));
  mcp::ServerOptions o;
  o.agent_act = [&](const std::string&, const std::string&, const std::string&, int) -> kk::Result<std::string> {
    return "--- result of screenshot ---\nscreenshot 1\n[image] " + shot.string() + "\n[image] /etc/passwd\n";
  };
  mcp::Server server(*f.idx, o);
  auto r = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"kk_agent_act","arguments":{"turn":"D-001","calls":[]}}})"));
  const auto& c = r["result"]["content"];
  REQUIRE(c.size() == 2);
  CHECK(c[0]["type"] == "text");
  CHECK(c[1]["type"] == "image");
  CHECK(c[1]["mimeType"] == "image/png");
  CHECK(c[1]["data"] == "iVBORw0KGgo=");
}

TEST_CASE("mcp: the guide and the reference of the cards name the folders as the project calls them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  mcp::Server server(**idx, {});
  std::string said;
  for (const char* tool : {"kk_guide", "kk_ksl_reference"}) {
    const json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", json::object()}}}};
    said += json::parse(*server.handle(req.dump()))["result"]["content"][0]["text"].get<std::string>() + "\n";
  }
  CHECK_MESSAGE(base::contains(said, "`include/` (contract headers), `code/`, `checks/contract/`"), said);
  CHECK_MESSAGE(base::contains(said, "src/stream/ring -> stream.ring"), said);
  const auto usual = test::usual_folders(said);
  CHECK_MESSAGE(usual.empty(), usual);
}

TEST_CASE("mcp: a notes project gets its own guide, also before the index has read anything") {
  test::TempDir d;
  test::write(d / "project.ksl", "@project kb\nlang    notes\n");
  test::write(d / "blocks/ideas/block.ksl", "@block ideas\npurpose what may be tried\n");
  auto idx = analysis::Index::open(d.path());
  REQUIRE(idx);
  mcp::Server server(**idx, {});
  const auto said = json::parse(*server.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"kk_guide","arguments":{}}})"));
  const auto text = said["result"]["content"][0]["text"].get<std::string>();
  CHECK_MESSAGE(text.starts_with("# Karkas notes project"), text.substr(0, 200));
}

TEST_CASE("mcp: the answer to a proposal repeats no card, a stored change shows what changes (bugs.txt 41)") {
  McpFixture f;
  mcp::ServerOptions o;
  const std::string cards =
      "--- /dev/null\n+++ b/blocks/dsp/reverb/block.ksl\n+@block dsp.reverb\n+purpose adds a reverb\n+kind    leaf\n+files   src/reverb.cpp\n"
      "--- a/blocks/dsp/chain/block.ksl\n+++ b/blocks/dsp/chain/block.ksl\n @block dsp.chain\n-purpose runs effects\n+purpose runs the effects\n kind    leaf\n"
      " thread  main\n fn      process(Frame[]) -> void\n call    dsp.echo:process\n call    dsp.gain:process\n+call    dsp.reverb:process\n inv     keeps the length\n"
      "--- a/blocks/mix/block.ksl\n+++ /dev/null\n-@block mix\n-purpose mixes\n";
  o.propose_change = [&](const std::string&, const std::string&, const std::string&) -> kk::Result<std::string> { return "proposed C-0002. Cards it would write:\n" + cards; };
  o.changes = [&](const std::string&) -> kk::Result<std::string> { return "@change C-0002\nstatus pending\n+ @block dsp.reverb\n\n" + cards; };
  mcp::Server server(*f.idx, o);
  const auto call = [&](const std::string& name, const json& args) {
    const json req = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", name}, {"arguments", args}}}};
    return json::parse(*server.handle(req.dump()))["result"]["content"][0]["text"].get<std::string>();
  };
  const std::string diff = "+ @block dsp.reverb\n+ purpose \"adds a reverb\"\n+ kind leaf\n~ @block dsp.chain\n+ purpose runs the effects\n+ call dsp.reverb:process\n- @block mix";
  CHECK(call("kk_propose_change", {{"reason", "reverb"}, {"diff", diff}}) ==
        "proposed C-0002. Cards it would write:\n+ blocks/dsp/reverb/block.ksl  new, 4 lines\n~ blocks/dsp/chain/block.ksl  +2 -1\n- blocks/mix/block.ksl  removed\n"
        "Beside the lines of your diff:\n  blocks/dsp/reverb/block.ksl: +files   src/reverb.cpp\n  blocks/dsp/chain/block.ksl: -purpose runs effects\n"
        "(kk_changes with its id shows the change in its cards)\n");
  CHECK(call("kk_changes", {{"id", "C-0002"}}) ==
        "@change C-0002\nstatus pending\n+ @block dsp.reverb\n\n+ blocks/dsp/reverb/block.ksl  new, 4 lines\n~ blocks/dsp/chain/block.ksl  +2 -1\n"
        " @block dsp.chain\n-purpose runs effects\n+purpose runs the effects\n kind    leaf\n thread  main\n ...\n call    dsp.echo:process\n call    dsp.gain:process\n"
        "+call    dsp.reverb:process\n inv     keeps the length\n- blocks/mix/block.ksl  removed\n");
}
