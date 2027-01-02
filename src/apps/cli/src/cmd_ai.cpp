// karkas ai — discover available AI providers (API keys, local servers, MCP clients)
// and connect them to the current project (docs/adr/0055).
#include <fmt/format.h>

#include <iostream>
#include <cstdlib>
#include <thread>
#include <chrono>

#include "app.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/http.hpp"
#include "kk/models/hub.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/project_files.hpp"

namespace kk::cli {
namespace {

fs::path try_root(const App& app) {
  if (!app.project_opt.empty()) {
    fs::path p = base::normalize(app.project_opt);
    return fs::exists(p / "project.ksl") ? p : fs::path();
  }
  auto r = project::find_project_root(fs::current_path());
  return r ? *r : fs::path();
}

void print_scan_text(const models::DiscoveryResult& res, const fs::path& root, const project::Config* cfg,
                     const models::AiHealth* health, bool show_all) {
  if (!root.empty() && cfg != nullptr && health != nullptr) {
    std::cout << fmt::format("Project: {}  (mode: {}, status: {})\n", root.string(), cfg->agents_mode, health->summary);
    for (const auto& issue : health->issues) std::cout << "  ! " << issue << "\n";
    std::cout << "\n";
  }

  const bool apis = project::own_agents_on();  // docs/adr/0128
  if (apis) std::cout << "API providers:\n";
  int shown_apis = 0;
  for (const auto& a : res.apis) {
    if (!show_all && !a.ready && !a.installed) continue;
    ++shown_apis;
    const char* mark = a.ready ? "[READY]" : (a.installed ? "[FOUND]" : "[  -  ]");
    std::cout << fmt::format("  {} {:<12} {:<24} {}\n", mark, a.preset_id, a.name, a.status);
    if (a.ready && !a.default_strong.empty()) {
      std::cout << fmt::format("                       models: strong={}, medium={}, cheap={}\n", a.default_strong, a.default_medium,
                               a.default_cheap);
    }
  }
  if (apis && shown_apis == 0) {
    std::cout << "  (none detected — set an API key env var like DEEPSEEK_API_KEY / OPENAI_API_KEY / GEMINI_API_KEY,\n"
                 "   or start Ollama / LM Studio; run `karkas ai --all` to list all supported providers)\n";
  }

  std::cout << (apis ? "\n" : "") << "MCP clients:\n";
  int shown_clients = 0;
  for (const auto& c : res.clients) {
    if (!show_all && !c.found && !c.connected) continue;
    ++shown_clients;
    const char* mark = !c.dead_command.empty() ? "[DEAD ]" : c.connected ? "[CONN ]" : (c.found ? "[FOUND]" : "[  -  ]");
    std::cout << fmt::format("  {} {:<12} {:<24} {}\n", mark, c.id, c.name, c.status);
  }
  if (shown_clients == 0) {
    std::cout << "  (no known MCP client found — you can still use `karkas ai connect generic` to write .mcp.json)\n";
  }

  std::cout << "\nConnect to this project:\n";
  if (!apis) {
    // Only the clients are left.
  } else if (const auto* best = res.best_api()) {
    std::cout << fmt::format("  API: karkas ai use {}\n", best->preset_id);
  } else {
    std::cout << "  API: karkas ai use <deepseek|openai|gemini|openrouter|anthropic|ollama|lmstudio>\n";
  }
  const models::DiscoveredClient* first_client = nullptr;
  bool any_connected = false;
  for (const auto& c : res.clients) {
    const bool works = c.connected && c.dead_command.empty();
    any_connected = any_connected || works;
    if (first_client == nullptr && c.found && !works && c.id != "generic") first_client = &c;
  }
  if (first_client != nullptr) {
    std::cout << fmt::format("  MCP: karkas ai connect {}\n", first_client->id);
  } else if (!any_connected) {
    std::cout << "  MCP: karkas ai connect <agy|cursor|vscode|codex|gemini|claude|generic>\n";
  } else {
    std::cout << "  MCP: every MCP client found here is connected\n";
  }
  if (cfg != nullptr && !cfg->models.empty() && !(cfg->tool() && !apis)) {
    std::cout << "\nConnected AIs ([models.*], assign them per level or block: karkas-gui Project -> AI, or [levels] / [blocks]):\n";
    for (const auto& [name, t] : cfg->models) {
      std::string what = t.is_mcp() ? fmt::format("MCP  {}", t.bound_client().empty() ? std::string("any client")
                                                                                       : models::mcp_client_name(t.bound_client()))
                                    : fmt::format("API  {}", t.provider);
      std::string model = models::mcp_tier_model(t);
      std::cout << fmt::format("  {:<14} {:<26} {}\n", name, what, model.empty() ? std::string("(client's own model)") : model);
    }
  }
}

std::string client_ids() {
  std::vector<std::string> ids;
  for (const auto& k : models::mcp_client_kinds()) ids.push_back(k.id);
  return base::join(ids, ", ");
}

// The Hub of login and account (docs/adr/0062): --hub, KARKAS_HUB, or [hub] url of the configuration.
std::string hub_address(const std::string& opt) {
  if (!opt.empty()) return opt;
  if (const char* h = std::getenv("KARKAS_HUB"); h != nullptr && *h != '\0') return h;
  auto cfg = project::load_config(fs::current_path());
  return cfg ? cfg->hub_url : std::string();
}

AutoRegister reg_hub([](CLI::App& cli, App& /*app*/) {
  static std::string hub;
  auto* login = cli.add_subcommand("login", "log in to Karkas Hub for Karkas AI: a code you confirm in the browser (ADR 0062)");
  login->add_option("--hub", hub, "the Hub's address (saved as [hub] url in ~/.config/karkas/config.toml)");
  login->callback([] {
    const auto address = hub_address(hub);
    if (address.empty()) die(models::kKarkasAiUnavailable);
    const auto http = models::web_transport();
    const char* host = std::getenv("HOSTNAME");
    auto d = models::start_device_login(*http, address, host != nullptr ? host : "karkas");
    if (!d) die(d.error().str());
    // Flushed: a script or the GUI reading a pipe must see the code while the command waits.
    std::cout << fmt::format("Open {} and enter the code {} (it waits up to {} minutes)\n", d->verify_url, d->user_code, d->expires_s / 60)
              << std::flush;
    const auto until = base::unix_now() + d->expires_s;
    while (base::unix_now() < until) {
      std::this_thread::sleep_for(std::chrono::seconds(d->interval_s));
      auto r = models::poll_device_login(*http, address, d->device_code);
      if (!r) die(r.error().str());
      if (!*r) continue;
      if (auto w = models::save_credentials(**r); !w) die(w.error().str());
      // Remember the Hub for the next commands.
      const auto user_cfg = base::config_home() / "karkas" / "config.toml";
      auto text = base::read_file(user_cfg).value_or("");
      if (auto t = project::set_config_value(text, "hub", "url", address)) (void)base::write_file(user_cfg, *t);
      std::cout << "logged in" << ((*r)->user.empty() ? std::string() : " as " + (*r)->user) << "; the token is in "
                << models::credentials_path().string() << " (owner only)\n";
      return;
    }
    die("the code expired: run karkas login again");
  });
  auto* logout = cli.add_subcommand("logout", "log out of Karkas Hub and forget the token");
  logout->callback([] {
    auto c = models::load_credentials();
    if (c && !c->hub.empty() && !c->access_token.empty()) {
      const auto http = models::web_transport();
      (void)models::logout(*http, c->hub, c->access_token);
    }
    if (auto r = models::delete_credentials(); !r) die(r.error().str());
    std::cout << "logged out\n";
  });
  auto* account = cli.add_subcommand("account", "Karkas Hub account: user, plan, subscription, usage today");
  account->add_option("--hub", hub, "the Hub's address");
  account->callback([] {
    const auto address = hub_address(hub);
    const auto token = models::hub_token();
    if (token.empty()) die("not logged in: karkas login");
    if (address.empty()) die(models::kKarkasAiUnavailable);
    const auto http = models::web_transport();
    auto a = models::fetch_account(*http, address, token);
    if (!a) die(a.error().str());
    std::cout << fmt::format("user {}\nplan {}\nstatus {}\n", a->user, a->plan, a->status);
    if (!a->usage_today.empty()) std::cout << "today " << a->usage_today << "\n";
  });
});

AutoRegister reg_ai([](CLI::App& cli, App& app) {
  const bool apis = project::own_agents_on();  // docs/adr/0128
  auto* cmd = cli.add_subcommand("ai", apis ? "discover available AI providers (API keys, local servers, MCP clients) and connect them"
                                            : "find the AIs of this computer that can use Karkas (Claude Code, Cursor, Codex, ...) and connect them");
  static bool show_all = false;
  static bool as_json = false;
  static bool no_probe = false;
  cmd->add_flag("--all", show_all, "list all that are supported, not only detected ones");
  cmd->add_flag("--json", as_json, "output machine-readable JSON");
  cmd->add_flag("--no-probe", no_probe, "skip probing local HTTP servers (Ollama, LM Studio, ...)");

  cmd->callback([&app, cmd] {
    if (!cmd->get_subcommands().empty()) return;
    fs::path root = try_root(app);
    models::DiscoverOptions opts;
    opts.project_root = root;
    opts.probe_local = !no_probe;
    auto res = models::discover(opts);
    std::optional<project::Config> cfg;
    std::optional<models::AiHealth> health;
    if (!root.empty()) {
      if (auto c = project::load_config(root)) {
        cfg = std::move(*c);
        health = models::check_ai_health(*cfg, opts);
      }
    }
    if (as_json) {
      std::cout << models::discovery_to_json(res, root, cfg ? &*cfg : nullptr, health ? &*health : nullptr);
    } else {
      print_scan_text(res, root, cfg ? &*cfg : nullptr, health ? &*health : nullptr, show_all);
    }
  });

  // karkas ai use <preset>
  auto* use = cmd->add_subcommand("use", "configure project models ([models.*]) from a provider preset or discovered server");
  static std::string preset_id;
  static std::string single_model, strong_model, medium_model, cheap_model;
  static bool use_no_probe = false;
  if (!apis) use->group("");  // not shown; it says why
  use->add_option("provider", preset_id, "provider id (deepseek, openai, gemini, openrouter, anthropic, groq, mistral, xai, ollama, lmstudio, llamacpp, vllm, jan)")
      ->required();
  use->add_option("--model", single_model, "use this model for all three tiers (strong/medium/cheap)");
  use->add_option("--strong", strong_model, "model for the strong tier");
  use->add_option("--medium", medium_model, "model for the medium tier");
  use->add_option("--cheap", cheap_model, "model for the cheap tier");
  use->add_flag("--no-probe", use_no_probe, "do not probe local server for live model list");
  use->callback([&app] {
    if (!project::own_agents_on()) die(project::kOwnAgentsOff);
    fs::path root = app.root();
    models::DiscoverOptions opts;
    opts.project_root = root;
    opts.probe_local = !use_no_probe;
    auto res = models::discover(opts);
    const models::DiscoveredApi* found = res.find_api(preset_id);
    std::optional<models::DiscoveredApi> fallback;
    if (found == nullptr) {
      fallback = models::api_from_preset(preset_id);
      if (!fallback) {
        std::vector<std::string> ids;
        for (const auto& p : models::provider_presets()) ids.push_back(p.id);
        die(fmt::format("unknown provider '{}' (known: {})", preset_id, base::join(ids, ", ")));
      }
      found = &*fallback;
    }
    std::string ms = !strong_model.empty() ? strong_model : single_model;
    std::string mm = !medium_model.empty() ? medium_model : single_model;
    std::string mc = !cheap_model.empty() ? cheap_model : single_model;
    auto r = models::apply_api_preset(root, *found, ms, mm, mc);
    if (!r) die(r.error().str());
    std::cout << *r << "\n";
    if (!found->local && !found->ready && !found->api_key_env.empty()) {
      std::cout << fmt::format("note: {} is not set in this shell yet; export it before running agents\n", found->api_key_env);
    } else if (found->local && !found->ready) {
      std::cout << fmt::format("note: local server {} did not respond; start it before running agents\n", found->base_url);
    }
  });

  // karkas ai connect <client>
  auto* connect = cmd->add_subcommand("connect", apis ? "register `karkas mcp` in an AI client. Where the agents of Karkas work, also add its MCP tier and switch the "
                                                        "project to MCP mode (--keep-mode: only add the tier)"
                                                      : "give Karkas to an AI of this computer: it gets the schema, the checks and the way back as its tools");
  static std::string client_id;
  static bool connect_keep_mode = false;
  static std::string chat_model;
  connect->add_option("client", client_id, "client id (" + client_ids() + ")")->required();
  auto* keep = connect->add_flag("--keep-mode", connect_keep_mode,
                                 "only add the MCP tier [models.mcp_<client>] for chosen levels or blocks; keep [agents] mode (e.g. api)");
  if (!apis) keep->group("");  // there is no other mode (docs/adr/0128)
  connect->add_option("--chat-model", chat_model,
                      "Claude Code: the model its chats on this project start with (sonnet, opus, ...; default = your own); /model changes it in a chat");
  connect->callback([&app] {
    fs::path root = app.root();
    if (!chat_model.empty() && client_id != "claude") die("--chat-model is for claude");
    auto r = models::connect_mcp_client(root, client_id, {}, !connect_keep_mode);
    if (!r) die(r.error().str());
    std::cout << r->summary << "\n";
    if (!r->tier_name.empty()) {  // none where the AI of the user does the work (docs/adr/0123)
      std::cout << fmt::format("added [models.{}]: assign it to a level or block (karkas-gui Project -> AI, or [levels] 1 = \"{}\"); "
                               "its turns go only to {}\n",
                               r->tier_name, r->tier_name, models::mcp_client_name(client_id));
    }
    (void)edit::write_agent_guide(root, "AGENTS.md");
    if (client_id == "claude") {
      (void)edit::write_agent_guide(root, "CLAUDE.md");
      if (auto cfg = project::load_config(root)) {
        if (auto g = edit::write_claude_agents(root, *cfg); g && !g->written.empty()) {
          std::cout << "wrote Claude Code subagents: " << base::join(g->written, ", ") << "\n";
        }
      }
    }
    if (!chat_model.empty()) {
      if (auto m = models::set_claude_chat_model(root, chat_model == "default" ? std::string() : chat_model); !m) die(m.error().str());
      std::cout << "chats of this project start with the model: " << chat_model << " (/model changes it in a chat)\n";
    }
    std::cout << "next: " << r->next_step << "\n";
  });

  // karkas ai disconnect <client | provider>
  auto* disconnect = cmd->add_subcommand("disconnect", "take `karkas mcp` out of an AI client's config and remove its MCP tier, or remove "
                                                       "every tier of a provider (karkas ai use), with the roles, levels and blocks that "
                                                       "named them");
  static std::string gone_id;
  static bool gone_api = false;
  disconnect->add_option("client", gone_id, "client id (" + client_ids() + ") or provider id (deepseek, openai, ollama, ...)")->required();
  disconnect->add_flag("--api", gone_api, "the id is a provider, also where a client has the same id (gemini)");
  disconnect->callback([&app] {
    fs::path root = app.root();
    const auto& kinds = models::mcp_client_kinds();
    const bool client = std::any_of(kinds.begin(), kinds.end(), [](const auto& k) { return k.id == gone_id; });
    if (gone_api || !client) {
      models::DiscoverOptions opts;
      opts.project_root = root;
      opts.probe_local = false;
      auto res = models::discover(opts);
      std::optional<models::DiscoveredApi> api;
      if (const auto* f = res.find_api(gone_id)) api = *f;
      if (!api) api = models::api_from_preset(gone_id);
      if (!api) die(fmt::format("unknown client or provider '{}' (clients: {})", gone_id, client_ids()));
      auto r = models::disconnect_api(root, *api);
      if (!r) die(r.error().str());
      std::cout << r->summary << "\n";
      if (auto cfg = project::load_config(root); cfg && fs::is_directory(root / ".claude" / "agents")) (void)edit::write_claude_agents(root, *cfg);
      if (!r->next_step.empty()) std::cout << "next: " << r->next_step << "\n";
      return;
    }
    auto r = models::disconnect_mcp_client(root, gone_id);
    if (!r) die(r.error().str());
    std::cout << r->summary << "\n";
    if (auto cfg = project::load_config(root); cfg && (cfg->mcp_claude_only() || fs::is_directory(root / ".claude" / "agents"))) {
      (void)edit::write_claude_agents(root, *cfg);
    }
    if (!r->next_step.empty()) std::cout << "next: " << r->next_step << "\n";
  });
});

}  // namespace
}  // namespace kk::cli
