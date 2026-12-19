#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "kk/core/cancel.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/clients.hpp"
#include "kk/llm/connect_api.hpp"
#include "kk/llm/connect_client.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/health.hpp"
#include "kk/llm/presets.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/llm/mcp_queue.hpp"
#include "kk/llm/turn_json.hpp"
#include "kk/llm/factory.hpp"
#include "kk/llm/provider.hpp"
#include "kk/test/support.hpp"
#include "kk/test/http.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;
#include "kk/llm/hub.hpp"

namespace {

// A Hub in memory: each path answers from a queue (the last answer repeats); requests are recorded.
struct FakeHub final : llm::IHttpTransport {
  std::map<std::string, std::vector<llm::HttpResponse>> answers;
  std::vector<llm::HttpRequest> seen;
  kk::Result<llm::HttpResponse> reply(const llm::HttpRequest& req) {
    seen.push_back(req);
    auto path = req.url.substr(req.url.find("/v1/"));
    auto it = answers.find(path);
    if (it == answers.end() || it->second.empty()) return llm::HttpResponse{404, {}, R"({"message":"no such path"})"};
    auto r = it->second.front();
    if (it->second.size() > 1) it->second.erase(it->second.begin());
    return r;
  }
  kk::Result<llm::HttpResponse> post(const llm::HttpRequest& req) override { return reply(req); }
  kk::Result<llm::HttpResponse> get(const llm::HttpRequest& req) override { return reply(req); }
  [[nodiscard]] std::string header(std::size_t i, const std::string& name) const {
    for (const auto& [k, v] : seen[i].headers) {
      if (k == name) return v;
    }
    return {};
  }
};

}  // namespace

TEST_CASE("hub: login by device code, pending first, then the token saved for the owner only") {
  FakeHub hub;
  hub.answers["/v1/auth/device"] = {{200, {}, R"({"device_code":"dc1","user_code":"ABCD-1234","verify_url":"https://hub.test/d","interval_s":1,"expires_s":60})"}};
  hub.answers["/v1/auth/token"] = {{400, {}, R"({"error":"authorization_pending"})"},
                                   {200, {}, R"({"access_token":"tok","refresh_token":"ref","expires_s":3600,"user":"ann"})"}};
  auto d = llm::start_device_login(hub, "https://hub.test/", "laptop");
  REQUIRE_MESSAGE(d, (d ? "" : d.error().str()));
  CHECK(d->user_code == "ABCD-1234");
  CHECK(hub.seen[0].url == "https://hub.test/v1/auth/device");
  CHECK(hub.header(0, "x-karkas-protocol") == "1");
  auto first = llm::poll_device_login(hub, "https://hub.test", d->device_code);
  REQUIRE(first);
  CHECK_FALSE(first->has_value());
  auto second = llm::poll_device_login(hub, "https://hub.test", d->device_code);
  REQUIRE(second);
  REQUIRE(second->has_value());
  CHECK((*second)->access_token == "tok");
  CHECK((*second)->user == "ann");

  test::TempDir tmp{"creds"};
  auto path = tmp.path() / "karkas" / "credentials.json";
  REQUIRE(llm::save_credentials(**second, path));
#ifndef _WIN32  // owner only; Windows keeps the rights of the user's own folder
  CHECK((std::filesystem::status(path).permissions() & std::filesystem::perms::all) ==
        (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif
  auto back = llm::load_credentials(path);
  REQUIRE(back);
  CHECK(back->access_token == "tok");
  CHECK(llm::hub_token(path) == "tok");
  REQUIRE(llm::delete_credentials(path));
  CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("hub: a schema role's turn goes to the Hub with its role and comes back as tool calls") {
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {{200, {}, R"({"content":[{"type":"text","text":"routing"},{"type":"tool_use","id":"tu_1","name":"dispatch","input":{"block":"dsp"}}],
                                             "stop_reason":"tool_use","usage":{"input":900,"output":40,"cache_read":700}})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "tok";
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.model = "schema";
  req.system = {llm::ContentBlock::make_text("You are the ORCHESTRATOR.")};
  req.tools = {{"dispatch", "send the ticket down", R"({"type":"object"})", false}};
  req.messages = {{"user", {llm::ContentBlock::make_text("a bug")}}};
  req.meta_json = R"({"journal":"r1.jsonl","ticket":"T-0001","role":"orchestrator","block":"root"})";
  auto r = p.send(req);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(r->tool_uses().size() == 1);
  CHECK(r->tool_uses()[0]->name == "dispatch");
  CHECK(r->usage.cache_read_tokens == 700);
  REQUIRE(hub.seen.size() == 1);
  CHECK(hub.header(0, "authorization") == "Bearer tok");
  auto body = json::parse(hub.seen[0].body);
  CHECK(body["role"] == "orchestrator");
  CHECK(body["ticket"] == "T-0001");
  CHECK(body["system"] == "You are the ORCHESTRATOR.");
  CHECK(body["tools"][0]["name"] == "dispatch");
}

TEST_CASE("hub: errors say what to do, and fair use waits are retried") {
  CHECK(core::contains(llm::HubProvider::error_text(401, "{}"), "karkas login"));
  CHECK(core::contains(llm::HubProvider::error_text(402, "{}"), "subscription"));
  CHECK(core::contains(llm::HubProvider::error_text(403, R"({"message":"role not allowed"})"), "role not allowed"));
  CHECK(core::contains(llm::HubProvider::error_text(409, "{}"), "update Karkas"));
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {{429, {{"retry-after", "1"}}, R"({"error":"fair_use"})"}, {200, {}, R"({"content":[{"type":"text","text":"ok"}]})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "tok";
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.messages = {{"user", {llm::ContentBlock::make_text("x")}}};
  auto r = p.send(req);
  REQUIRE(r);
  CHECK(r->text() == "ok");
  CHECK(hub.seen.size() == 2);
  llm::HubOptions none = o;
  none.token.clear();
  CHECK_FALSE(llm::HubProvider(hub, none).send(req));
}

TEST_CASE("hub: a tier on Karkas AI without a login is a health problem, never a missing key") {
  test::TempDir tmp{"hub_health"};
  llm::DiscoverOptions opts;
  opts.probe_local = false;
  opts.config_home = tmp.path();
  opts.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  core::Config cfg;
  for (const char* t : {"strong", "medium", "cheap"}) cfg.models[t] = {"karkas_ai", "schema"};
  auto unavailable = llm::check_ai_health(cfg, opts);
  CHECK(unavailable.state == llm::AiHealth::State::HubLogin);
  REQUIRE_FALSE(unavailable.issues.empty());
  CHECK(core::contains(unavailable.issues[0], "not available yet"));
  cfg.hub_url = "https://hub.test";
  auto h = llm::check_ai_health(cfg, opts);
  CHECK(h.state == llm::AiHealth::State::HubLogin);
  CHECK(h.summary == "Karkas AI: not logged in");
  REQUIRE(llm::save_credentials({"https://hub.test", "tok", "", 0, "ann"}, tmp.path() / "karkas" / "credentials.json"));
  CHECK(llm::check_ai_health(cfg, opts).state == llm::AiHealth::State::Ready);
  CHECK(core::ModelTier{"karkas_ai", "schema"}.key_env().empty());
}

TEST_CASE("hub: thinking blocks go to the Hub and back unchanged, a late error after keep-alive spaces is retried") {
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {
      {200, {}, R"(     {"error":"model_busy","message":"busy","status":503,"retry_after":1})"},
      {200, {}, R"(   {"content":[{"type":"thinking","thinking":"","signature":"sig-2"},{"type":"tool_use","id":"tu_2","name":"dispatch","input":{}}],"stop_reason":"tool_use"})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "tok";
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.tools = {{"dispatch", "send the ticket down", R"({"type":"object"})", false}};
  llm::ContentBlock thinking;
  thinking.type = llm::ContentBlock::Type::Other;
  thinking.raw_json = R"({"type":"thinking","thinking":"","signature":"sig-1"})";
  llm::ContentBlock call;
  call.type = llm::ContentBlock::Type::ToolUse;
  call.id = "tu_1";
  call.name = "dispatch";
  req.messages = {{"user", {llm::ContentBlock::make_text("a bug")}},
                  {"assistant", {thinking, call}},
                  {"user", {llm::ContentBlock::make_tool_result("tu_1", "no such block", true)}}};
  auto r = p.send(req);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(hub.seen.size() == 2);
  auto body = json::parse(hub.seen[1].body);
  CHECK(body["messages"][1]["content"][0]["signature"] == "sig-1");
  CHECK(body["messages"][1]["content"][1]["name"] == "dispatch");
  REQUIRE(r->content.size() == 2);
  CHECK(r->content[0].type == llm::ContentBlock::Type::Other);
  CHECK(core::contains(r->content[0].raw_json, "sig-2"));
  CHECK(r->tool_uses().size() == 1);
}

TEST_CASE("hub: an ended access token is refreshed once with the saved refresh token") {
  test::TempDir tmp{"hub_refresh"};
  auto creds = tmp.path() / "karkas" / "credentials.json";
  REQUIRE(llm::save_credentials({"https://hub.test", "old", "ref-1", 0, "ann"}, creds));
  FakeHub hub;
  hub.answers["/v1/ai/turn"] = {{401, {}, R"({"error":"unauthorized"})"}, {200, {}, R"({"content":[{"type":"text","text":"ok"}]})"}};
  hub.answers["/v1/auth/refresh"] = {{200, {}, R"({"access_token":"new","refresh_token":"ref-2","expires_s":3600,"user":"ann"})"}};
  llm::HubOptions o;
  o.hub = "https://hub.test";
  o.token = "old";
  o.credentials = creds;
  o.retry.sleep = [](std::chrono::milliseconds) {};
  llm::HubProvider p(hub, o);
  llm::Request req;
  req.messages = {{"user", {llm::ContentBlock::make_text("x")}}};
  auto r = p.send(req);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->text() == "ok");
  REQUIRE(hub.seen.size() == 3);
  CHECK(hub.header(2, "authorization") == "Bearer new");
  auto saved = llm::load_credentials(creds);
  REQUIRE(saved);
  CHECK(saved->refresh_token == "ref-2");
  // Without a Hub address Karkas AI is "not available yet", whatever the login.
  llm::HubOptions none;
  none.token = "tok";
  auto n = llm::HubProvider(hub, none).send(req);
  REQUIRE_FALSE(n);
  CHECK(core::contains(n.error().message, "not available yet"));
}

TEST_CASE("hub: team project calls carry the method and the login, errors carry the Hub's words (ADR 0066)") {
  FakeHub hub;
  hub.answers["/v1/projects/game-x/assignments/dsp"] = {{422, {}, R"({"error":"not_assignable","message":"dsp holds the shared block x"})"}};
  hub.answers["/v1/projects"] = {{201, {}, R"({"name":"game-x","git":"https://hub.test/git/game-x.git"})"}};
  auto made = llm::hub_api(hub, "https://hub.test", "POST", "/v1/projects", R"({"name":"game-x"})", "tok");
  REQUIRE(made);
  CHECK(core::contains(*made, "game-x.git"));
  CHECK(hub.seen[0].method.empty());  // POST
  auto refused = llm::hub_api(hub, "https://hub.test", "PUT", "/v1/projects/game-x/assignments/dsp", R"({"member":"alice"})", "tok");
  REQUIRE_FALSE(refused);
  CHECK(core::contains(refused.error().message, "holds the shared block"));
  CHECK(hub.seen[1].method == "PUT");
  CHECK(hub.header(1, "authorization") == "Bearer tok");
  CHECK_FALSE(llm::hub_api(hub, "", "GET", "/v1/projects", "", "tok"));     // no Hub: not available yet
  CHECK_FALSE(llm::hub_api(hub, "https://hub.test", "GET", "/v1/projects", "", ""));  // not logged in
}

TEST_CASE("hub: git's credential helper answers only for the Hub's host") {
  const std::string req = "protocol=https\nhost=hub.test:8443\npath=git/game-x.git\n\n";
  CHECK(llm::git_credential_answer(req, "https://hub.test:8443", "kha_1") == "username=karkas\npassword=kha_1\n");
  CHECK(llm::git_credential_answer("protocol=https\nhost=github.com\n\n", "https://hub.test:8443", "kha_1").empty());
  CHECK(llm::git_credential_answer(req, "https://hub.test:8443", "").empty());
}
