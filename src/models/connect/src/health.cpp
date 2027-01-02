#include "kk/models/health.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/http.hpp"
#include "kk/models/hub.hpp"
#include "kk/models/machine.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::vector<std::string> launch_clients(const project::Config& cfg, const DiscoverOptions& opts) {
  std::vector<std::string> out;
  auto add = [&](const std::string& id) {
    if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
  };
  const auto clients = discover_clients(opts);
  // The clients of the project: connected (their own config names karkas for this project) and installed.
  bool connected_other = false;
  bool connected_claude = false;
  for (const auto& c : clients) {
    if (!c.connected) continue;
    if (c.id == "claude") {
      connected_claude = true;
    } else if (c.id != "generic") {
      connected_other = true;
    }
  }
  auto has_tier = [&](std::string_view id) {
    return std::any_of(cfg.models.begin(), cfg.models.end(),
                       [&](const auto& kv) { return kv.second.is_mcp() && kv.second.bound_client() == id; });
  };
  // Claude Code gets an MCP config of its own: it needs no registration. It starts where it is the project's client
  // (connected, chosen, a tier bound to it) or where no other client is: not next to the user's Cursor (ADR 0075).
  const bool claude_tier = has_tier("claude");
  const bool claude_installed = !exe_find(opts, cfg.mcp_launch_command.empty() ? "claude" : cfg.mcp_launch_command).empty();
  const bool claude_ready =
      claude_installed && (connected_claude || cfg.mcp_claude_only() || claude_tier || !connected_other || opts.project_root.empty());

  if (cfg.mcp_claude_only() && claude_ready) add("claude");
  // First the MCP AIs explicitly in [models.*] of this project, then other connected clients, then Claude Code.
  for (int pass = 0; pass < 2; ++pass) {
    for (const auto& c : clients) {
      if (!c.connected || c.id == "claude" || !c.can_launch || c.binary.empty()) continue;
      if ((pass == 0) == has_tier(c.id)) add(c.id);
    }
    if ((pass == 0) == (claude_tier || connected_claude) && claude_ready) add("claude");
  }
  return out;
}

std::string launch_client_for(std::string_view turn_client, const std::vector<std::string>& ready) {
  if (turn_client.empty()) return ready.empty() ? std::string() : ready.front();
  return std::find(ready.begin(), ready.end(), turn_client) != ready.end() ? std::string(turn_client) : std::string();
}

std::string resolve_launch(const project::Config& cfg, const DiscoverOptions& opts) {
  if (cfg.mcp_launch != "auto") return cfg.mcp_launch;
  if (env_get(opts, kServedByClient)) return {};
  return launch_clients(cfg, opts).empty() ? std::string() : std::string("auto");
}

namespace {

// Where the AI of the user does the work it needs a client that has Karkas, and nothing else (docs/adr/0123).
AiHealth client_health(const DiscoverOptions& opts) {
  AiHealth h;
  std::vector<std::string> names;
  std::string any;
  for (const auto& c : discover_clients(opts)) {
    if (!c.connected) continue;
    if (c.id == "generic") any = c.name;
    if (c.dead_command.empty()) {
      names.push_back(c.name);
      continue;
    }
    h.issues.push_back(fmt::format("{} cannot start Karkas: {} names \"{}\", which is not there. Connect it again: `karkas ai connect {}`", c.name,
                                   c.entry_path.string(), c.dead_command, c.id));
    if (h.unconnected_client.empty()) h.unconnected_client = c.id;
  }
  if (!names.empty()) {
    h.state = AiHealth::State::Ready;
    if (names.size() > 1) std::erase(names, any);  // the file of another one that is named already
    h.summary = base::join(names, ", ");
    return h;
  }
  h.state = AiHealth::State::McpNoClient;
  h.summary = "no AI connected";
  if (h.issues.empty()) h.issues.emplace_back("No AI has Karkas in this project yet: connect the one you use, `karkas ai connect claude` (or cursor, codex, ...)");
  h.detail = h.issues.front();
  return h;
}

}  // namespace

AiHealth check_ai_health(const project::Config& cfg, const DiscoverOptions& opts) {
  AiHealth h;
  // Mode mcp with client "any": any MCP client answers every turn, the tiers are only hints (ADR 0055).
  const bool tiers_are_hints = cfg.mcp() && !cfg.mcp_claude_only();
  if (cfg.tool()) return client_health(opts);
  if (!cfg.mcp() && cfg.models.empty()) {
    h.state = AiHealth::State::NoModels;
    h.summary = "AI not configured";
    h.detail = "No [models.*] tiers in karkas.toml. Connect an API or MCP client in Project -> AI.";
    h.issues = {h.detail};
    return h;
  }

  // The tiers the agents will use and where: [roles] (a worker on "auto" goes by the size of its task:
  // cheap, medium or strong), the roles' defaults, [levels], [blocks] and the escalation chain.
  std::map<std::string, std::vector<std::string>> used;
  static const std::map<std::string, std::string, std::less<>> kRoleDefaults = {
      {"architect", "strong"}, {"orchestrator", "strong"}, {"navigator", "medium"}, {"tester", "cheap"},
      {"integration_tester", "medium"}, {"composer", "medium"}, {"ask", "cheap"}, {"designer", "medium"}};
  auto use = [&](const std::string& tier, std::string where) {
    if (!tier.empty()) used[tier].push_back(std::move(where));
  };
  auto by_role = [&](const std::string& role, const std::string& tier) {
    if (tier.empty()) return;
    if (tier != "auto") return use(tier, "role " + role);
    if (role == "worker") {
      for (const char* t : {"cheap", "medium", "strong"}) use(t, "worker routing");
    } else if (auto d = kRoleDefaults.find(role); d != kRoleDefaults.end()) {
      use(d->second, "role " + role);
    }
  };
  for (const auto& [role, tier] : cfg.roles) by_role(role, tier);
  for (const auto& [role, tier] : kRoleDefaults) {
    if (!cfg.roles.contains(role)) by_role(role, "auto");
  }
  if (!cfg.roles.contains("worker")) by_role("worker", "auto");
  if (const auto own = cfg.roles.find("assistant"); own == cfg.roles.end() || own->second == "auto") use(cfg.assistant_tier(), "the chat");
  for (const auto& [lv, tier] : cfg.levels) use(tier, fmt::format("level {}", lv));
  for (const auto& [block, tier] : cfg.block_tiers) use(tier, "block " + block);
  for (const auto& tier : cfg.escalate) use(tier, "escalation");
  use(cfg.task_tier, "the task");

  struct Issue {
    AiHealth::State state;
    std::string text;
  };
  std::vector<Issue> issues;
  auto where = [&](const std::string& tier) {
    auto w = used[tier];
    if (w.size() > 3) {
      w.resize(3);
      w.emplace_back("...");
    }
    return base::join(w, ", ");
  };

  // MCP clients connected to this project (only known with a project root; no network).
  std::optional<std::vector<DiscoveredClient>> clients;
  auto client_connected = [&](const std::string& id) -> std::optional<bool> {
    if (opts.project_root.empty()) return std::nullopt;
    if (!clients) clients = discover_clients(opts);
    for (const auto& c : *clients) {
      if (c.id == id) return c.connected;
    }
    return std::nullopt;  // a client Karkas does not know: it cannot tell
  };

  // An api_key_env that was not taken, used or not: a key pasted there sits in the file (ADR 0057).
  for (const auto& [name, t] : cfg.models) {
    if (t.key_env_error.empty() || !t.of.empty()) continue;
    issues.push_back({AiHealth::State::BadKeyVariable, fmt::format("[models.{}] {}", name, t.key_env_error)});
    if (h.bad_key_tier.empty()) {
      h.bad_key_tier = name;
      h.key_in_file = base::contains(t.key_env_error, "API key itself");
    }
  }

  // Logged in to the Hub: KARKAS_TOKEN or a saved token (the test hooks of opts apply).
  auto hub_logged_in = [&] {
    if (env_get(opts, "KARKAS_TOKEN")) return true;
    auto c = load_credentials(config_home_of(opts) / "karkas" / "credentials.json");
    return c && !c->access_token.empty();
  };
  std::unique_ptr<CurlTransport> owned_http;
  IHttpTransport* http = opts.http;
  std::set<std::string> missing_envs;
  std::set<std::string> unreachable;
  std::set<std::string> unconnected;
  bool uses_mcp_tier = false;
  bool uses_api_tier = false;
  for (const auto& [name, _] : used) {
    const auto* t = cfg.tier(name);
    if (t == nullptr) {
      if (!tiers_are_hints) {
        issues.push_back({AiHealth::State::UndefinedTier,
                          fmt::format("tier {} has no [models.{}] (used by {})", name, name, where(name))});
        if (h.undefined_tier.empty()) h.undefined_tier = name;
      }
      continue;
    }
    if (t->is_mcp()) {
      uses_mcp_tier = true;
      const auto client = t->bound_client();
      if (!client.empty() && !unconnected.contains(client)) {
        if (auto ok = client_connected(client); ok && !*ok) {
          unconnected.insert(client);
          issues.push_back({AiHealth::State::McpNoClient,
                            fmt::format("{} is not connected to this project (tier {}, used by {}): connect it in Project -> "
                                        "AI or `karkas ai connect {}`",
                                        mcp_client_name(client), name, where(name), client)});
          if (h.unconnected_client.empty()) h.unconnected_client = client;
        }
      }
      continue;
    }
    if (cfg.mcp()) continue;  // mode mcp: an API tier only names a strength, no key or server is used
    uses_api_tier = true;
    if (!t->key_env_error.empty()) continue;  // reported above
    if (t->provider == "karkas_ai") {  // docs/adr/0062: a login, not a key
      if (cfg.hub_url.empty()) {
        issues.push_back({AiHealth::State::HubLogin, std::string(kKarkasAiUnavailable)});
      } else if (!hub_logged_in()) {
        issues.push_back({AiHealth::State::HubLogin, fmt::format("Karkas AI is not logged in (tier {}): karkas login", name)});
      }
      continue;
    }
    if (t->model.empty()) {
      issues.push_back({AiHealth::State::UndefinedTier, fmt::format("[models.{}] has no model", name)});
      if (h.undefined_tier.empty()) h.undefined_tier = name;
      continue;
    }
    if (t->provider == "openai_compat" && is_local_url(t->base_url)) {
      if (!opts.probe_local || unreachable.contains(t->base_url) || (opts.stop && opts.stop())) continue;
      if (http == nullptr) {
        owned_http = std::make_unique<CurlTransport>();
        http = owned_http.get();
      }
      if (!fetch_models(t->base_url, t->api_key_env, *http, opts.probe_timeout_ms, opts.get_env)) {
        unreachable.insert(t->base_url);
        issues.push_back({AiHealth::State::LocalUnreachable, fmt::format("Cannot reach local server at {} (tier {})", t->base_url, name)});
        if (h.unreachable_url.empty()) h.unreachable_url = t->base_url;
      }
      continue;
    }
    const std::string env_name = t->key_env();
    if (!env_get(opts, env_name) && !missing_envs.contains(env_name)) {
      missing_envs.insert(env_name);
      issues.push_back({AiHealth::State::MissingKey,
                        fmt::format("Set {} in the environment (tier {}), or switch AI in Project -> AI.", env_name, name)});
      if (h.missing_env.empty()) h.missing_env = env_name;
    }
  }

  // A client whose karkas entry cannot start Karkas looks connected and serves nothing (ADR 0084).
  if ((cfg.mcp() || uses_mcp_tier) && !opts.project_root.empty()) {
    if (!clients) clients = discover_clients(opts);
    std::set<fs::path> told;  // .mcp.json is Claude Code's and any other client's: one line
    for (const auto& c : *clients) {
      if (!c.connected || c.dead_command.empty() || !told.insert(c.entry_path).second) continue;
      issues.push_back({AiHealth::State::McpNoClient,
                        fmt::format("{} cannot start Karkas: {} names \"{}\", which is not there. Connect it again in Project -> AI "
                                    "or `karkas ai connect {}`",
                                    c.name, c.entry_path.string(), c.dead_command, c.id)});
      if (h.unconnected_client.empty()) h.unconnected_client = c.id;
    }
  }

  const std::string launch = cfg.mcp() ? resolve_launch(cfg, opts) : std::string();
  if (cfg.mcp()) {
    if (launch == "auto") {
      // The clients of the project start by themselves (ADR 0076): resolve_launch found at least one.
    } else if (launch == "custom") {
      if (base::trim(cfg.mcp_launch_template).empty()) {
        issues.push_back({AiHealth::State::McpNoClient, "[agents] launch = \"custom\" needs [agents] launch_template"});
      }
    } else if (!launch.empty()) {
      std::string cmd = (cfg.mcp_launch_command.empty() || (launch != "claude" && cfg.mcp_launch_command == "claude"))
                            ? launch
                            : cfg.mcp_launch_command;
      if (exe_find(opts, cmd).empty()) {
        issues.push_back({AiHealth::State::McpNoClient,
                          fmt::format("[agents] launch = \"{}\" needs '{}' on PATH", launch, cmd)});
      }
    } else if (!opts.project_root.empty()) {
      // Every turn waits for a client: at least one must have karkas registered for this project.
      if (!clients) clients = discover_clients(opts);
      bool any = std::any_of(clients->begin(), clients->end(), [](const DiscoveredClient& c) { return c.connected; });
      if (!any) {
        issues.push_back({AiHealth::State::McpNoClient,
                          "No MCP client has karkas registered for this project: connect one in Project -> AI or `karkas ai "
                          "connect <client>`"});
      }
    }
  }

  for (const auto& i : issues) h.issues.push_back(i.text);
  if (!issues.empty()) {
    const auto worst = std::min_element(issues.begin(), issues.end(), [](const Issue& a, const Issue& b) {
      return static_cast<int>(a.state) < static_cast<int>(b.state);
    });
    h.state = worst->state;
    h.detail = worst->text;
    switch (h.state) {
      case AiHealth::State::BadKeyVariable:
        h.summary = h.key_in_file ? "API key in karkas.toml" : fmt::format("bad api_key_env in [models.{}]", h.bad_key_tier);
        break;
      case AiHealth::State::MissingKey:
        h.summary = h.missing_env + " not set";
        break;
      case AiHealth::State::HubLogin:
        h.summary = "Karkas AI: not logged in";
        break;
      case AiHealth::State::LocalUnreachable:
        h.summary = "Local AI offline";
        break;
      case AiHealth::State::UndefinedTier:
        h.summary = fmt::format("no [models.{}]", h.undefined_tier);
        break;
      case AiHealth::State::McpNoClient:
        h.summary = h.unconnected_client.empty() ? std::string("MCP client missing")
                                                 : mcp_client_name(h.unconnected_client) + " not connected";
        break;
      default:
        h.summary = "AI not configured";
        break;
    }
    return h;
  }
  h.state = AiHealth::State::Ready;
  if (cfg.mcp()) {
    std::string started = launch;
    if (launch == "auto") {
      std::vector<std::string> names;
      for (const auto& id : launch_clients(cfg, opts)) names.push_back(mcp_client_name(id));
      started = base::join(names, ", ");
    }
    h.summary = launch == "custom"      ? "MCP (custom launcher)"
                : !launch.empty()       ? fmt::format("MCP (launch: {})", started)
                : cfg.mcp_claude_only() ? "MCP (Claude Code)"
                                        : "MCP";
  } else {
    h.summary = uses_mcp_tier && uses_api_tier ? "API + MCP" : uses_mcp_tier ? "MCP" : "API";
  }
  return h;
}

std::string discovery_to_json(const DiscoveryResult& res, const fs::path& project_root, const project::Config* cfg,
                              const AiHealth* health) {
  json j;
  j["apis"] = json::array();
  for (const auto& a : res.apis) {
    j["apis"].push_back({{"id", a.preset_id},
                         {"name", a.name},
                         {"provider", a.provider},
                         {"base_url", a.base_url},
                         {"api_key_env", a.api_key_env},
                         {"local", a.local},
                         {"ready", a.ready},
                         {"installed", a.installed},
                         {"status", a.status},
                         {"models", a.models},
                         {"default_strong", a.default_strong},
                         {"default_medium", a.default_medium},
                         {"default_cheap", a.default_cheap}});
  }
  j["clients"] = json::array();
  for (const auto& c : res.clients) {
    j["clients"].push_back({{"id", c.id},
                            {"name", c.name},
                            {"found", c.found},
                            {"connected", c.connected},
                            {"dead_command", c.dead_command},
                            {"binary", c.binary},
                            {"config_path", c.config_path.string()},
                            {"can_launch", c.can_launch},
                            {"launch_experimental", c.launch_experimental},
                            {"status", c.status}});
  }
  if (!project_root.empty() && cfg != nullptr && health != nullptr) {
    j["project"] = {{"root", project_root.string()},
                    {"mode", cfg->agents_mode},
                    {"health", health->summary},
                    {"detail", health->detail},
                    {"issues", health->issues}};
  }
  return base::dump_json(j, 2) + "\n";
}

}  // namespace kk::models
