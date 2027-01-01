#include "kk/models/discover.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <expected>
#include <fmt/format.h>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/http.hpp"
#include "kk/models/machine.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/own_agents.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string strip_trailing_slash(std::string s) {
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
}

std::vector<std::string> parse_ollama_tags(const std::string& body) {
  std::vector<std::string> out;
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("models") || !j["models"].is_array()) return out;
  for (const auto& m : j["models"]) {
    if (m.is_object() && m.contains("name") && m["name"].is_string()) {
      auto name = m["name"].get<std::string>();
      if (!name.empty()) out.push_back(std::move(name));
    }
  }
  return out;
}

std::vector<std::string> parse_openai_models(const std::string& body) {
  std::vector<std::string> out;
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) return out;
  for (const auto& m : j["data"]) {
    if (m.is_object() && m.contains("id") && m["id"].is_string()) {
      auto id = m["id"].get<std::string>();
      if (!id.empty()) out.push_back(std::move(id));
    }
  }
  return out;
}

std::string normalize_ollama_host(std::string host) {
  host = std::string(base::trim(host));
  if (host.empty()) return "http://127.0.0.1:11434";
  if (!host.starts_with("http://") && !host.starts_with("https://")) host = "http://" + host;
  host = strip_trailing_slash(host);
  if (host.ends_with("/v1")) host.resize(host.size() - 3);
  return host;
}

}  // namespace

bool is_local_url(std::string_view base_url) {
  if (base_url.empty()) return false;
  auto low = base::to_lower(std::string(base_url));
  auto scheme = low.find("://");
  std::string_view host = scheme == std::string::npos ? std::string_view(low) : std::string_view(low).substr(scheme + 3);
  auto slash = host.find('/');
  if (slash != std::string_view::npos) host = host.substr(0, slash);
  // Strip port (handle [::1]:port).
  if (host.starts_with("[")) {
    auto close = host.find(']');
    if (close != std::string_view::npos) host = host.substr(1, close - 1);
  } else if (auto colon = host.find(':'); colon != std::string_view::npos) {
    host = host.substr(0, colon);
  }
  return host == "localhost" || host == "127.0.0.1" || host == "::1" || host == "0.0.0.0" || host.ends_with(".local");
}

Result<std::vector<std::string>> client_models(std::string_view client, const DiscoverOptions& opts) {
  if (client != "agy" && client != "opencode") return kk::fail("models", fmt::format("{} has no list of its models", mcp_client_name(client)));
  const auto program = find_client_program(std::string(client), opts);
  if (program.empty()) return kk::fail("models", fmt::format("{} is not installed", mcp_client_name(client)));
  base::RunOptions run;
  run.argv = {program, "models"};
  run.timeout = std::chrono::seconds(20);
  run.stop = opts.stop;
  run.stop_time = std::chrono::seconds(1);
  auto r = base::run(run);
  if (!r) return std::unexpected(r.error());
  std::vector<std::string> out, lines;
  for (const auto& line : base::split(r->output, '\n')) {  // "<id>" or "<id><tab><name>", other lines are talk
    const auto tab = line.find('\t');
    const std::string id(base::trim(line.substr(0, tab))), name(tab == std::string::npos ? std::string_view() : base::trim(std::string_view(line).substr(tab)));
    const auto word = [](char c) { return c > ' ' && c < 127; };
    if (!id.empty() && std::ranges::all_of(id, word) && std::ranges::find(out, id) == out.end()) {
      out.push_back(id);
      lines.push_back(name.empty() ? id : id + "\t" + name);
    }
  }
  if (!r->ok() || out.empty()) return kk::fail("models", fmt::format("{} did not name its models", mcp_client_name(client)));
  (void)base::write_file(known_models_file(client, opts), base::join(lines, "\n") + "\n");  // for the choice in the window, and for who starts it
  return out;
}

Result<std::vector<std::string>> fetch_models(std::string_view base_url, std::string_view api_key_env,
                                                  IHttpTransport& http, int timeout_ms,
                                                  const std::function<std::optional<std::string>(std::string_view)>& get_env) {
  if (base_url.empty()) return kk::fail("http", "empty base_url");
  std::string base = strip_trailing_slash(std::string(base_url));
  bool looks_ollama = base::contains(base, ":11434");
  std::vector<std::pair<std::string, std::string>> headers;
  if (!api_key_env.empty()) {
    std::optional<std::string> key;
    if (get_env) {
      key = get_env(api_key_env);
    } else if (const char* v = std::getenv(std::string(api_key_env).c_str()); v != nullptr && *v != '\0') {
      key = v;
    }
    if (key && !key->empty()) headers.emplace_back("authorization", "Bearer " + *key);
  }

  // Try Ollama /api/tags first when hitting port 11434.
  if (looks_ollama) {
    std::string root = base.ends_with("/v1") ? base.substr(0, base.size() - 3) : base;
    HttpRequest req;
    req.url = root + "/api/tags";
    req.timeout_ms = timeout_ms;
    req.headers = headers;
    auto r = http.get(req);
    if (r && r->status == 200) return parse_ollama_tags(r->body);
  }

  // OpenAI-compatible GET /models (base_url usually already ends with /v1).
  HttpRequest req;
  req.url = base + "/models";
  req.timeout_ms = timeout_ms;
  req.headers = headers;
  auto r = http.get(req);
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("http", fmt::format("HTTP {} from {}", r->status, req.url));
  return parse_openai_models(r->body);
}

const DiscoveredApi* DiscoveryResult::best_api() const {
  // Prefer a ready cloud provider first (user explicitly configured an API key), then a running local server.
  for (const auto& a : apis) {
    if (a.ready && !a.local) return &a;
  }
  for (const auto& a : apis) {
    if (a.ready && a.local) return &a;
  }
  return nullptr;
}

const DiscoveredApi* DiscoveryResult::find_api(std::string_view preset_id) const {
  for (const auto& a : apis) {
    if (a.preset_id == preset_id) return &a;
  }
  return nullptr;
}

const DiscoveredClient* DiscoveryResult::find_client(std::string_view client_id) const {
  for (const auto& c : clients) {
    if (c.id == client_id) return &c;
  }
  return nullptr;
}

bool DiscoveryResult::has_claude_code() const {
  const auto* c = find_client("claude");
  return c != nullptr && c->found;
}

bool DiscoveryResult::any_ready() const {
  if (best_api() != nullptr) return true;
  for (const auto& c : clients) {
    if (c.found && c.id != "generic") return true;
  }
  return false;
}

DiscoveryResult discover(const DiscoverOptions& opts) {
  DiscoveryResult res;
  const bool apis = project::own_agents_on();  // else nobody may use one (docs/adr/0128): none is looked for, no server is asked
  std::unique_ptr<CurlTransport> owned_http;
  IHttpTransport* http = opts.http;
  if (apis && opts.probe_local && http == nullptr) {
    owned_http = std::make_unique<CurlTransport>();
    http = owned_http.get();
  }
  const fs::path home = home_of(opts);
  const fs::path cfg_home = config_home_of(opts);
  std::error_code ec;

  // 1. API providers (cloud env vars + local servers).
  for (const auto& p : provider_presets()) {
    if (!apis) break;
    DiscoveredApi d;
    d.preset_id = p.id;
    d.name = p.name;
    d.provider = p.provider;
    d.base_url = p.base_url;
    d.api_key_env = p.api_key_env;
    d.local = p.local;
    d.default_strong = p.strong.model;
    d.default_medium = p.medium.model;
    d.default_cheap = p.cheap.model;
    d.models = p.suggested_models;

    if (!p.local) {
      std::string matched_env;
      if (env_get(opts, p.api_key_env)) {
        matched_env = p.api_key_env;
      } else {
        for (const auto& alt : p.alt_key_envs) {
          if (env_get(opts, alt)) {
            matched_env = alt;
            break;
          }
        }
      }
      if (!matched_env.empty()) {
        d.api_key_env = matched_env;
        d.ready = true;
        d.installed = true;
        d.status = matched_env + " is set";
      } else {
        d.status = p.api_key_env + " not set";
      }
      res.apis.push_back(std::move(d));
      continue;
    }

    // Local server.
    std::string probe_url = p.probe_url;
    if (p.id == "ollama") {
      if (auto oh = env_get(opts, "OLLAMA_HOST")) {
        auto norm = normalize_ollama_host(*oh);
        d.base_url = norm + "/v1";
        probe_url = norm + "/api/tags";
      }
    }
    bool bin_found = !p.binary.empty() && !exe_find(opts, p.binary).empty();
    bool dir_found = false;
    if (p.id == "ollama") dir_found = fs::is_directory(home / ".ollama", ec);
    if (p.id == "lmstudio") {
      dir_found = fs::is_directory(home / ".lmstudio", ec) || fs::is_directory(home / ".cache" / "lm-studio", ec);
    }
    if (p.id == "jan") dir_found = fs::is_directory(home / "jan", ec) || fs::is_directory(cfg_home / "Jan", ec);
    d.installed = bin_found || dir_found;

    if (opts.probe_local && http != nullptr && !probe_url.empty() && !(opts.stop && opts.stop())) {
      HttpRequest req;
      req.url = probe_url;
      req.timeout_ms = opts.probe_timeout_ms;
      auto r = http->get(req);
      if (r && r->status == 200) {
        auto live = p.probe_kind == "ollama" ? parse_ollama_tags(r->body) : parse_openai_models(r->body);
        d.ready = true;
        d.installed = true;
        if (!live.empty()) {
          d.models = live;
          auto pick = pick_local_tiers(live, p.strong.model);
          d.default_strong = pick.strong;
          d.default_medium = pick.medium;
          d.default_cheap = pick.cheap;
          d.status = fmt::format("running ({} model{})", live.size(), live.size() == 1 ? "" : "s");
        } else {
          d.status = "running (no models loaded yet)";
        }
      }
    }
    if (!d.ready) {
      d.status = d.installed ? "installed (server not running)" : "not running";
    }
    res.apis.push_back(std::move(d));
  }

  // Sort APIs: ready first (cloud keys, then running local), then installed local, then others.
  std::stable_sort(res.apis.begin(), res.apis.end(), [](const DiscoveredApi& a, const DiscoveredApi& b) {
    auto rank = [](const DiscoveredApi& x) {
      if (x.ready && !x.local) return 0;
      if (x.ready && x.local) return 1;
      if (x.installed) return 2;
      return 3;
    };
    return rank(a) < rank(b);
  });

  // 2. MCP clients.
  res.clients = discover_clients(opts);

  return res;
}

}  // namespace kk::models
