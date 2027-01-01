// Karkas Hub client (docs/adr/0062).
#include "kk/models/hub.hpp"

#include <memory>
#include <fmt/format.h>

#include <cstdlib>
#include <nlohmann/json.hpp>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/http.hpp"
#include "kk/models/provider.hpp"
#include "kk/models/turn_json.hpp"
#include "kk/models/types.hpp"

#ifndef KARKAS_HUB_CLIENT_VERSION
#define KARKAS_HUB_CLIENT_VERSION "dev"
#endif

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string trim_slash(std::string_view s) {
  std::string out(s);
  while (!out.empty() && out.back() == '/') out.pop_back();
  return out;
}

HttpRequest request(std::string_view hub, std::string_view path, const json& body, std::string_view token = {}) {
  HttpRequest r;
  r.url = trim_slash(hub) + std::string(path);
  r.headers = {{"content-type", "application/json"},
               {"x-karkas-protocol", std::to_string(kHubProtocol)},
               {"x-karkas-client", std::string("karkas ") + KARKAS_HUB_CLIENT_VERSION}};
  if (!token.empty()) r.headers.emplace_back("authorization", "Bearer " + std::string(token));
  r.body = body.is_null() ? std::string() : base::dump_json(body);
  r.timeout_s = 30;
  return r;
}

}  // namespace

fs::path credentials_path() { return base::config_home() / "karkas" / "credentials.json"; }

Result<HubCredentials> load_credentials(const fs::path& path) {
  auto text = base::read_file(path);
  if (!text) return std::unexpected(text.error());
  auto j = json::parse(*text, nullptr, false);
  if (!j.is_object()) return kk::fail("hub", "credentials file is not JSON: " + path.string());
  HubCredentials c;
  c.hub = base::json_str(j, "hub");
  c.access_token = base::json_str(j, "access_token");
  c.refresh_token = base::json_str(j, "refresh_token");
  c.user = base::json_str(j, "user");
  if (j.contains("expires_at") && j["expires_at"].is_number_integer()) c.expires_at = j["expires_at"].get<std::int64_t>();
  return c;
}

VoidResult save_credentials(const HubCredentials& c, const fs::path& path) {
  json j = {{"hub", c.hub}, {"access_token", c.access_token}, {"refresh_token", c.refresh_token}, {"expires_at", c.expires_at}, {"user", c.user}};
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (auto r = base::write_file(path, base::dump_json(j, 2) + "\n"); !r) return r;
  fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
  if (ec) return kk::fail("hub", fmt::format("cannot restrict {} to its owner: {}", path.string(), ec.message()));
  return {};
}

VoidResult delete_credentials(const fs::path& path) {
  std::error_code ec;
  fs::remove(path, ec);
  if (ec) return kk::fail("hub", fmt::format("cannot remove {}: {}", path.string(), ec.message()));
  return {};
}

std::string hub_token(const fs::path& path) {
  if (const char* t = std::getenv("KARKAS_TOKEN"); t != nullptr && *t != '\0') return t;
  auto c = load_credentials(path);
  return c ? c->access_token : std::string();
}

Result<DeviceCode> start_device_login(IHttpTransport& http, std::string_view hub, std::string_view device_name) {
  if (hub.empty()) return kk::fail("hub", "no Hub address: set [hub] url in ~/.config/karkas/config.toml or pass --hub");
  auto r = http.post(request(hub, "/v1/auth/device", json{{"client", "karkas"}, {"device_name", device_name}}));
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("hub", HubProvider::error_text(r->status, r->body));
  auto j = json::parse(r->body, nullptr, false);
  DeviceCode d;
  d.device_code = base::json_str(j, "device_code");
  d.user_code = base::json_str(j, "user_code");
  d.verify_url = base::json_str(j, "verify_url");
  if (j.is_object() && j.contains("interval_s") && j["interval_s"].is_number_integer()) d.interval_s = std::max(1, j["interval_s"].get<int>());
  if (j.is_object() && j.contains("expires_s") && j["expires_s"].is_number_integer()) d.expires_s = j["expires_s"].get<int>();
  if (d.device_code.empty() || d.user_code.empty() || d.verify_url.empty()) return kk::fail("hub", "the Hub sent no device code");
  return d;
}

Result<std::optional<HubCredentials>> poll_device_login(IHttpTransport& http, std::string_view hub, std::string_view device_code) {
  auto r = http.post(request(hub, "/v1/auth/token", json{{"device_code", device_code}}));
  if (!r) return std::unexpected(r.error());
  auto j = json::parse(r->body, nullptr, false);
  if (r->status == 400 && (base::json_str(j, "error") == "authorization_pending" || base::json_str(j, "error") == "slow_down")) return std::nullopt;
  if (r->status != 200) return kk::fail("hub", HubProvider::error_text(r->status, r->body));
  HubCredentials c;
  c.hub = std::string(hub);
  c.access_token = base::json_str(j, "access_token");
  c.refresh_token = base::json_str(j, "refresh_token");
  c.user = base::json_str(j, "user");
  if (j.is_object() && j.contains("expires_s") && j["expires_s"].is_number_integer()) c.expires_at = base::unix_now() + j["expires_s"].get<int>();
  if (c.access_token.empty()) return kk::fail("hub", "the Hub sent no token");
  return std::optional<HubCredentials>(std::move(c));
}

VoidResult logout(IHttpTransport& http, std::string_view hub, std::string_view token) {
  auto r = http.post(request(hub, "/v1/auth/logout", json::object(), token));
  if (!r) return std::unexpected(r.error());
  if (r->status != 200 && r->status != 204 && r->status != 401) return kk::fail("hub", HubProvider::error_text(r->status, r->body));
  return {};
}

Result<HubCredentials> refresh_login(IHttpTransport& http, std::string_view hub, std::string_view refresh_token) {
  auto r = http.post(request(hub, "/v1/auth/refresh", json{{"refresh_token", refresh_token}}));
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("hub", HubProvider::error_text(r->status == 400 ? 401 : r->status, r->body));
  auto j = json::parse(r->body, nullptr, false);
  HubCredentials c;
  c.hub = std::string(hub);
  c.access_token = base::json_str(j, "access_token");
  c.refresh_token = base::json_str(j, "refresh_token");
  c.user = base::json_str(j, "user");
  if (j.is_object() && j.contains("expires_s") && j["expires_s"].is_number_integer()) c.expires_at = base::unix_now() + j["expires_s"].get<int>();
  if (c.access_token.empty()) return kk::fail("hub", "the Hub sent no token");
  return c;
}

Result<std::string> hub_api(IHttpTransport& http, std::string_view hub, std::string_view method, std::string_view path,
                                const std::string& body_json, std::string_view token) {
  if (hub.empty()) return kk::fail("config", kKarkasAiUnavailable);
  if (token.empty()) return kk::fail("hub", "not logged in: karkas login");
  auto req = request(hub, path, nullptr, token);
  req.body = body_json;
  Result<HttpResponse> r;
  if (method == "GET") {
    r = http.get(req);
  } else {
    req.method = method == "POST" ? std::string() : std::string(method);
    r = http.post(req);
  }
  if (!r) return std::unexpected(r.error());
  if (r->status < 200 || r->status >= 300) {
    auto j = json::parse(r->body, nullptr, false);
    auto message = base::json_str(j, "message");
    if (r->status == 401 || r->status == 402 || r->status == 409) return kk::fail("hub", HubProvider::error_text(r->status, r->body));
    return kk::fail("hub", message.empty() ? fmt::format("the Hub answered HTTP {}", r->status) : message);
  }
  return r->body;
}

std::string git_credential_answer(std::string_view request, std::string_view hub, std::string_view token) {
  std::string host;
  for (const auto& line : base::split(request, '\n')) {
    if (line.starts_with("host=")) host = base::trim(line.substr(5));
  }
  // The Hub's host[:port] from its address.
  std::string_view h = hub;
  if (auto p = h.find("://"); p != std::string_view::npos) h = h.substr(p + 3);
  if (auto p = h.find('/'); p != std::string_view::npos) h = h.substr(0, p);
  if (host.empty() || token.empty() || host != h) return {};
  return fmt::format("username=karkas\npassword={}\n", token);
}

Result<HubAccount> fetch_account(IHttpTransport& http, std::string_view hub, std::string_view token) {
  auto req = request(hub, "/v1/me", nullptr, token);
  auto r = http.get(req);
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("hub", HubProvider::error_text(r->status, r->body));
  auto j = json::parse(r->body, nullptr, false);
  HubAccount a;
  a.user = base::json_str(j, "user");
  a.plan = base::json_str(j, "plan");
  a.status = base::json_str(j, "status");
  if (j.is_object() && j.contains("usage_today")) a.usage_today = j["usage_today"].is_string() ? j["usage_today"].get<std::string>() : j["usage_today"].dump();
  return a;
}

HubProvider::HubProvider(IHttpTransport& http, HubOptions opts) : http_(http), opts_(std::move(opts)) {}

namespace {

// A block of a turn for the Hub: the known kinds as the MCP bridge writes them, and a block the API returned
// verbatim (thinking blocks must reach the model unchanged).
json hub_block(const ContentBlock& b) {
  if (!b.raw_json.empty()) {
    auto raw = json::parse(b.raw_json, nullptr, false);
    if (raw.is_object()) return raw;
  }
  switch (b.type) {
    case ContentBlock::Type::Text:
      return {{"type", "text"}, {"text", b.text}};
    case ContentBlock::Type::ToolUse: {
      auto input = json::parse(b.input_json, nullptr, false);
      return {{"type", "tool_use"}, {"id", b.id}, {"name", b.name}, {"input", input.is_object() ? input : json::object()}};
    }
    case ContentBlock::Type::ToolResult:
      return {{"type", "tool_result"}, {"tool_use_id", b.tool_use_id}, {"content", b.text}, {"is_error", b.is_error}};
    case ContentBlock::Type::Other:
      break;
  }
  return nullptr;
}

// An answer of 200 whose body is an error (sent after keep-alive spaces) takes the status it names, so the
// retries treat it like that status.
void late_error(HttpResponse& r) {
  if (r.status != 200) return;
  auto j = json::parse(r.body, nullptr, false);
  if (!j.is_object() || !j.contains("error") || j.contains("content")) return;
  r.status = j.contains("status") && j["status"].is_number_integer() ? j["status"].get<int>() : 503;
  if (j.contains("retry_after") && j["retry_after"].is_number_integer()) r.headers["retry-after"] = std::to_string(j["retry_after"].get<int>());
}

}  // namespace

std::string HubProvider::request_json(const Request& req) {
  // The turn as the MCP bridge writes it (system, tools), its messages with every block the API returned, plus
  // who asks: role, block, ticket, run.
  auto j = json::parse(turn_request_json(req, ""), nullptr, false);
  if (!j.is_object()) j = json::object();
  j.erase("id");
  json messages = json::array();
  for (const auto& m : req.messages) {
    json content = json::array();
    for (const auto& b : m.content) {
      if (auto x = hub_block(b); !x.is_null()) content.push_back(std::move(x));
    }
    messages.push_back({{"role", m.role}, {"content", std::move(content)}});
  }
  j["messages"] = std::move(messages);
  auto meta = json::parse(req.meta_json.empty() ? "{}" : req.meta_json, nullptr, false);
  j["role"] = base::json_str(meta, "role");
  j["block"] = base::json_str(meta, "block");
  j["ticket"] = base::json_str(meta, "ticket");
  j["run"] = base::json_str(meta, "journal");
  j["prompt"] = {{"id", base::json_str(meta, "role")}, {"version", KARKAS_HUB_CLIENT_VERSION}};
  if (req.max_tokens > 0) j["max_tokens"] = req.max_tokens;
  if (!req.effort.empty()) j["effort"] = req.effort;
  return base::dump_json(j);
}

Result<Response> HubProvider::parse_response(const std::string& body) {
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("content") || !j["content"].is_array()) return kk::fail("hub", "the Hub's answer has no content");
  Response r;
  r.id = base::json_str(j, "id");
  r.model = "karkas_ai";
  r.stop_reason = base::json_str(j, "stop_reason");
  for (const auto& b : j["content"]) {
    const auto type = base::json_str(b, "type");
    if (type == "text") {
      r.content.push_back(ContentBlock::make_text(base::json_str(b, "text")));
    } else if (type == "tool_use") {
      ContentBlock c;
      c.type = ContentBlock::Type::ToolUse;
      c.id = base::json_str(b, "id");
      c.name = base::json_str(b, "name");
      c.input_json = b.contains("input") ? b["input"].dump() : "{}";
      r.content.push_back(std::move(c));
    } else if (!type.empty()) {  // thinking and the like: kept and sent back unchanged
      ContentBlock c;
      c.type = ContentBlock::Type::Other;
      c.raw_json = base::dump_json(b);
      r.content.push_back(std::move(c));
    }
  }
  if (r.stop_reason.empty()) r.stop_reason = r.tool_uses().empty() ? "end_turn" : "tool_use";
  if (j.contains("usage") && j["usage"].is_object()) {
    const auto& u = j["usage"];
    auto num = [&](const char* k) { return u.contains(k) && u[k].is_number_integer() ? u[k].get<std::int64_t>() : std::int64_t{0}; };
    r.usage.input_tokens = num("input");
    r.usage.output_tokens = num("output");
    r.usage.cache_read_tokens = num("cache_read");
    r.usage.cache_write_tokens = num("cache_write");
  }
  return r;
}

std::string HubProvider::error_text(int status, const std::string& body) {
  if (status == 200) return {};
  auto j = json::parse(body, nullptr, false);
  std::string message = base::json_str(j, "message");
  switch (status) {
    case 401:
      return "Karkas AI: not logged in or the session ended — run karkas login";
    case 402:
      return "Karkas AI: no active subscription — karkas account shows the plan";
    case 403:
      return "Karkas AI refused the request" + (message.empty() ? std::string() : ": " + message);
    case 409:
      return "Karkas AI: this Karkas is too old for the Hub — update Karkas";
    case 413:
      return "Karkas AI: the request is too large for this role";
    default:
      return fmt::format("Karkas AI: HTTP {}{}", status, message.empty() ? std::string() : ": " + message);
  }
}

Result<Response> HubProvider::send(const Request& req) {
  if (opts_.hub.empty()) return kk::fail("config", kKarkasAiUnavailable);
  if (opts_.token.empty()) return kk::fail("hub", "Karkas AI: not logged in — run karkas login");
  auto body = request_json(req);
  auto turn = [&] {
    return with_retries(opts_.retry, [&]() -> Result<HttpResponse> {
      auto h = request(opts_.hub, "/v1/ai/turn", nullptr, opts_.token);
      h.body = body;
      h.timeout_s = opts_.timeout_s;
      auto resp = http_.post(h);
      if (resp) late_error(*resp);
      return resp;
    });
  };
  auto r = turn();
  // The access token ended: the saved refresh token gets a new one, once.
  if (r && r->status == 401 && !opts_.credentials.empty()) {
    if (auto saved = load_credentials(opts_.credentials); saved && !saved->refresh_token.empty()) {
      if (auto fresh = refresh_login(http_, opts_.hub, saved->refresh_token)) {
        (void)save_credentials(*fresh, opts_.credentials);
        opts_.token = fresh->access_token;
        r = turn();
      }
    }
  }
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail(r->status == 401 || r->status == 402 ? "hub" : "http", error_text(r->status, r->body));
  return parse_response(r->body);
}

Result<std::int64_t> HubProvider::count_tokens(const Request& req) {
  std::int64_t n = 0;
  for (const auto& b : req.system) n += static_cast<std::int64_t>(base::estimate_tokens(b.text));
  for (const auto& m : req.messages) {
    for (const auto& b : m.content) n += static_cast<std::int64_t>(base::estimate_tokens(b.text) + base::estimate_tokens(b.input_json));
  }
  return n;
}

std::unique_ptr<IProvider> karkas_ai(IHttpTransport& http, HubOptions opts) {
  return std::make_unique<HubProvider>(http, std::move(opts));
}

}  // namespace kk::models
