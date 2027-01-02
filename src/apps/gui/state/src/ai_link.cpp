#include "kk/gui/ai_link.hpp"

#include <fmt/format.h>

#include <cstdlib>
#include <expected>
#include <filesystem>
#include <mutex>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/gui/chat.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/models/start_client.hpp"
#include "kk/project/block_ai.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

namespace {

// "level 2" / "block game" (Pin::by) in the interface language.
std::string by_text(const std::string& by) {
  if (by.starts_with("level ")) return fmt::format(fmt::runtime(tr("level {}")), by.substr(6));
  if (by.starts_with("block ")) return fmt::format(fmt::runtime(tr("block {}")), by.substr(6));
  return by;
}

}  // namespace

AiLink::AiLink(State& s) : s_(s) {
  reload();
  start_scan();
}

// The Claude Code subagents of the tiers follow the APIs (ADR 0013), only in projects that use Claude Code.
void AiLink::sync_claude_agents(const std::filesystem::path& root, const project::Config& cfg) {
  std::error_code ec;
  if (!cfg.mcp_claude_only() && !std::filesystem::is_directory(root / ".claude" / "agents", ec)) return;
  (void)edit::write_claude_agents(root, cfg);
}

void AiLink::say(std::string text, std::string next) {
  said_.text = std::move(text);
  said_.next = std::move(next);
  said_.failed = false;
}

void AiLink::report(const VoidResult& r) {
  said_.text = r ? std::string() : r.error().message;  // what went well shows in the rows
  said_.next.clear();
  said_.failed = !r;
}

void AiLink::reload() {
  auto c = project::load_config(s_.root);
  if (c) {
    cfg_ = std::move(*c);
    cfg_error_.clear();
  } else {
    cfg_error_ = c.error().str();
  }
  models::DiscoverOptions d;
  d.project_root = s_.root;
  launch_clients_ = models::launch_clients(cfg_, d);
  launch_now_ = cfg_.has_mcp_tier() ? models::resolve_launch(cfg_, d) : std::string();
  read_offers();
}

void AiLink::read_offers() {
  offers_.clear();
  for (const auto& [name, t] : cfg_.models) {
    if (!t.of.empty()) continue;
    // Mode mcp: a client answers for an API tier too, and it runs the models of its own vendor alone.
    if (cfg_.mcp() && !t.is_mcp() && t.claude_model().empty()) continue;
    if (auto o = models::model_offers(t); !o.empty()) offers_[name] = std::move(o);
  }
  if (!cfg_.tool()) return;
  for (const auto& c : found_.clients) {
    project::ModelTier t;
    t.provider = "mcp";
    t.mcp_client = c.id;
    if (!c.connected || offers_.contains(c.id)) continue;
    if (auto o = models::model_offers(t); !o.empty()) offers_[c.id] = std::move(o);
  }
}

const std::vector<models::ModelOffer>& AiLink::offers(const std::string& tier) const {
  static const std::vector<models::ModelOffer> none;
  const auto* t = cfg_.tier(tier);
  const auto it = offers_.find(t == nullptr || t->of.empty() ? tier : t->of);
  return it == offers_.end() ? none : it->second;
}

std::vector<std::string> AiLink::efforts(const std::string& tier) const {
  const auto* t = cfg_.tier(tier);
  if (t == nullptr) return models::client_effort_levels("");
  const auto model = models::mcp_tier_model(*t);
  const auto name = model.empty() ? std::string() : models::offered_name(offers(tier), model);
  for (const auto& o : offers(tier)) {
    if (o.name == name && !o.efforts.empty()) return o.efforts;
  }
  return models::effort_levels(*t);
}

std::string AiLink::model_name(const std::string& tier) const {
  const auto* t = cfg_.tier(tier);
  if (t == nullptr) return {};
  const auto model = models::mcp_tier_model(*t);
  const auto name = model.empty() ? std::string() : models::offered_name(offers(tier), model);
  return name.empty() ? model : name;
}

AiLink::Status AiLink::status() const {
  Status s;
  const auto& h = health_;
  using Health = models::AiHealth::State;
  if (!scanned_ || h.state == Health::Ready) {
    // What the agents use (the health check looks at the tiers in [roles] / [levels] / [blocks]), not every entry.
    s.ready = true;
    s.text = scanned_ && !h.summary.empty() ? h.summary : cfg_.tool() ? tr("My AI") : cfg_.mcp() ? "MCP" : cfg_.has_mcp_tier() ? "API + MCP" : "API";
    return s;
  }
  s.detail = h.detail;
  switch (h.state) {
    case Health::NoModels: s.text = tr("AI: not configured"); break;
    case Health::BadKeyVariable: s.text = h.key_in_file ? tr("AI: API key in karkas.toml!") : tr("AI: bad key variable"); break;
    case Health::MissingKey: s.text = fmt::format(fmt::runtime(tr("AI: {} not set")), h.missing_env); break;
    case Health::LocalUnreachable: s.text = tr("AI: local offline"); break;
    case Health::HubLogin: s.text = tr("Karkas AI: log in"); break;
    case Health::UndefinedTier: s.text = fmt::format(fmt::runtime(tr("AI: no [models.{}]")), h.undefined_tier); break;
    default:
      s.text = cfg_.tool() ? std::string(tr("Your AI is not connected"))
               : h.unconnected_client.empty() ? std::string(tr("MCP: no client connected"))
                                            : fmt::format(fmt::runtime(tr("MCP: {} not connected")), models::mcp_client_name(h.unconnected_client));
  }
  return s;
}

std::string AiLink::chat_ai() const {
  auto tier = cfg_.assistant_tier();
  if (s_.notes) {  // the notes have an assistant of their own (docs/adr/0039)
    const auto own = cfg_.roles.find("notes");
    const auto pin = cfg_.pin("", "notes");
    tier = !pin.tier.empty() ? pin.tier : own != cfg_.roles.end() && own->second != "auto" ? own->second : "medium";
  }
  const auto* t = cfg_.tier(tier);
  const Status now = status();
  if (t == nullptr || !now.ready) return now.text;
  const auto name = model_name(tier);
  // Mode mcp: the model of an API tier only names a strength (ADR 0024).
  return name.empty() || (cfg_.mcp() && !t->is_mcp()) ? now.text : name;
}

void AiLink::open_pages() {
  s_.open_settings(true, SettingsPage::AiConnect);
  start_scan();
}

void AiLink::start_scan() {
  {
    std::lock_guard lk(scan_->mu);
    if (scan_->scanning) return;
    scan_->scanning = true;
  }
  scanning_ = true;
  auto state = scan_;
  auto alive = s_.alive;
  auto wake = s_.wake;
  auto root = s_.root;
  auto cfg = cfg_;
  std::set<std::string> unknown;  // the clients of the project whose models were never asked for
  for (const auto& [name, t] : cfg.models) {
    const auto client = t.bound_client();
    if ((client == "agy" || client == "opencode") && models::known_client_models(client).empty()) unknown.insert(client);
  }
  aside_.start([unknown, state, alive, wake, root, cfg](const Aside::Stopped& stopped) {
    models::DiscoverOptions opts;
    opts.project_root = root;
    opts.probe_local = true;
    opts.probe_timeout_ms = 350;
    opts.stop = stopped;
    auto res = models::discover(opts);
    auto health = root.empty() ? models::AiHealth{} : models::check_ai_health(cfg, opts);
    auto names = unknown;
    for (const auto& c : res.clients) {  // each of them may be chosen for a block
      if (cfg.tool() && c.connected && !c.binary.empty() && (c.id == "agy" || c.id == "opencode") && models::known_client_models(c.id).empty()) names.insert(c.id);
    }
    {
      std::lock_guard lk(state->mu);
      state->result = std::move(res);
      state->health = std::move(health);
      state->has_result = true;
      state->scanning = false;
      ++state->serial;
    }
    if (alive && alive->load() && wake) wake();
    for (const auto& client : names) {  // last: a client may take its time to answer
      if (stopped() || !models::client_models(client, opts)) continue;
      std::lock_guard lk(state->mu);
      state->new_models = true;
    }
    if (!names.empty() && alive && alive->load() && wake) wake();
  });
}

void AiLink::poll_scan() {
  if (std::lock_guard lk(scan_->mu); std::exchange(scan_->new_models, false)) read_offers();
  std::lock_guard lk(scan_->mu);
  scanning_ = scan_->scanning;
  if (!scan_->has_result || scan_->serial == scan_seen_) return;
  scan_seen_ = scan_->serial;
  found_ = scan_->result;
  health_ = scan_->health;
  scanned_ = true;
  if (cfg_.tool()) read_offers();
}

void AiLink::connect_api(const models::DiscoveredApi& api) {
  if (s_.root.empty()) return;
  auto r = models::apply_api_preset(s_.root, api);
  if (!r) {
    report(std::unexpected(r.error()));
    return;
  }
  say(fmt::format(fmt::runtime(tr("Connected: {}")), api.name),
         !api.local && !api.ready && !api.api_key_env.empty() ? fmt::format(fmt::runtime(tr("Set {} and start Karkas again")), api.api_key_env)
         : api.local && !api.ready                            ? fmt::format(fmt::runtime(tr("Start the server at {}")), api.base_url)
                                                              : std::string());
  reload();
  sync_claude_agents(s_.root, cfg_);
  s_.worker.reload_config();
  start_scan();
}

void AiLink::add_api(const models::DiscoveredApi& api) {
  if (s_.root.empty()) return;
  std::string tier_name = api.preset_id;
  auto r = models::add_api_tier(s_.root, tier_name, api);
  if (!r) {
    report(std::unexpected(r.error()));
    return;
  }
  say(fmt::format(fmt::runtime(tr("Connected: {}")), tier_name));
  reload();
  sync_claude_agents(s_.root, cfg_);
  s_.worker.reload_config();
  start_scan();
}

void AiLink::connect_client(const std::string& client_id, bool switch_mode) {
  if (s_.root.empty()) return;
  auto r = models::connect_mcp_client(s_.root, client_id, {}, switch_mode);
  if (!r) {
    report(std::unexpected(r.error()));
    return;
  }
  (void)edit::write_agent_guide(s_.root, "AGENTS.md");
  reload();
  if (client_id == "claude") {
    (void)edit::write_agent_guide(s_.root, "CLAUDE.md");
    (void)edit::write_claude_agents(s_.root, cfg_);
  }
  s_.worker.reload_config();
  std::string next = client_id == "goose" ? std::string(tr("Add the karkas extension to Goose by hand")) : r->next_step;
  // A global config (Antigravity, Windsurf) holds one karkas entry: say which project lost it.
  if (auto p = r->summary.find(" (it replaced"); p != std::string::npos) next = r->summary.substr(p + 2) + "\n" + next;
  say(fmt::format(fmt::runtime(tr("Connected: {}")), r->tier_name), std::move(next));
  start_scan();
}

void AiLink::open_client(const std::string& client_id, const std::string& block) {
  const auto* c = found_.find_client(client_id);
  if (c == nullptr) return;
  models::StartWish wish{.folder = s_.root, .model = {}, .effort = {}, .task = {}};
  if (!block.empty()) {
    wish.task = fmt::format(fmt::runtime(tr("The block {} of this Karkas project is yours. Look at it (kk_view {}), then ask me what to do there.")), block, block);
    if (const auto own = project::block_ai(cfg_, block); own && own->client == client_id) {
      wish.model = own->model;
      wish.effort = own->effort;
    }
  }
  const auto r = models::start_client(*c, wish);
  if (!r) return report(std::unexpected(r.error()));
  std::string next;
  if (!wish.task.empty() && !r->takes_task) {
    ImGui::SetClipboardText(wish.task.c_str());
    next = tr("Its task is copied: paste it there.");
  }
  if (!wish.model.empty() && !r->takes_model) next += (next.empty() ? "" : " ") + fmt::format(fmt::runtime(tr("Choose the model there: {}")), wish.model);
  say(fmt::format(fmt::runtime(tr("Opened: {}")), c->name), std::move(next));
}

void AiLink::disconnect_client(const std::string& client_id) {
  if (s_.root.empty()) return;
  auto r = models::disconnect_mcp_client(s_.root, client_id);
  if (!r) {
    report(std::unexpected(r.error()));
    return;
  }
  reload();
  sync_claude_agents(s_.root, cfg_);
  s_.worker.reload_config();
  say(fmt::format(fmt::runtime(tr("Disconnected: {}")), models::mcp_client_name(client_id)), r->next_step);
  start_scan();
}

void AiLink::disconnect_api(const models::DiscoveredApi& api) {
  if (s_.root.empty()) return;
  auto r = models::disconnect_api(s_.root, api);
  if (!r) {
    report(std::unexpected(r.error()));
    return;
  }
  reload();
  sync_claude_agents(s_.root, cfg_);
  s_.worker.reload_config();
  say(fmt::format(fmt::runtime(tr("Disconnected: {}")), api.name), r->next_step);
  start_scan();
}

void AiLink::set_client(const std::string& client) {
  if (s_.root.empty()) return;
  auto r = project::write_config_value(s_.root, "agents", "client", std::optional<std::string>(client));
  reload();
  if (r && client == "claude") (void)edit::write_claude_agents(s_.root, cfg_);
  s_.worker.reload_config();
  report(r);
  start_scan();
}

void AiLink::set_launch(bool on) {
  if (s_.root.empty()) return;
  // "auto" is what a project without the line does (ADR 0075, 0076); "off" is a choice and is written down. A client
  // or "custom" named in the file becomes "auto" or "off"; [agents] launch_template stays for the user's own command.
  auto r = project::write_config_value(s_.root, "agents", "launch",
                                    on ? std::nullopt : std::optional<std::string>("off"));
  reload();
  // The user's own file may say "off" for every project: then this project says "auto" itself.
  if (r && on && cfg_.mcp_launch.empty()) {
    r = project::write_config_value(s_.root, "agents", "launch", std::optional<std::string>("auto"));
    reload();
  }
  s_.worker.reload_config();
  report(r);
  start_scan();
}

std::string AiLink::effective_model(const Model& m, const std::string& block) const {
  auto fmt_tier = [&](const std::string& tier) {
    const auto* t = cfg_.tier(tier);
    if (t == nullptr) return tier;
    return fmt::format("[{}] {}", (cfg_.mcp() || t->is_mcp()) ? "MCP" : "API", tier);
  };
  auto p = cfg_.pin(block);
  if (!p.tier.empty()) return fmt::format(fmt::runtime(tr("{} (pinned: {})")), fmt_tier(p.tier), by_text(p.by));
  std::string role = "orchestrator";
  if (!block.empty() && block != "root") {
    const auto* b = m.snap->block(block);
    role = b != nullptr && b->kind == "group" ? "navigator" : "worker";
  }
  auto it = cfg_.roles.find(role);
  std::string t = it == cfg_.roles.end() ? "auto" : it->second;
  if (t == "auto") return fmt::format(fmt::runtime(tr("by size of the task (role {})")), role);
  return fmt::format(fmt::runtime(tr("{} (role {})")), fmt_tier(t), role);
}

void AiLink::set_pin(const std::string& section, const std::string& key, const std::string& tier) {
  // The maps of the active mode: [levels] or [mcp.levels] (ADR 0024).
  const std::string written = cfg_.map_section(section);
  auto r = project::write_config_value(s_.root, written, key, tier.empty() ? std::nullopt : std::optional<std::string>(tier));
  reload();
  // Still pinned after erasing it from the project: the user file pins it; override with "".
  if (r && tier.empty() && section != "roles") {
    bool still = section == "levels" ? cfg_.levels.contains(std::atoi(key.c_str())) : cfg_.block_tiers.contains(key);
    if (still) {
      r = project::write_config_value(s_.root, written, key, std::string());
      reload();
    }
  }
  report(r);
  s_.worker.reload_config();
  start_scan();
}

void AiLink::set_task_ai(const std::string& tier) {
  const std::string section = cfg_.map_section("routing");
  auto r = project::write_config_value(s_.root, section, "task", tier.empty() ? std::nullopt : std::optional<std::string>(tier));
  reload();
  if (r && tier.empty() && !cfg_.task_tier.empty()) {  // the user's own file may still name one, as for set_pin
    r = project::write_config_value(s_.root, section, "task", std::string());
    reload();
  }
  report(r);
  s_.worker.reload_config();
  start_scan();
}

void AiLink::set_effort(const std::string& map, const std::string& key, const std::string& level) {
  const std::string section = map.empty() ? "effort" : "effort." + map;
  auto r = project::write_config_value(s_.root, section, key, level.empty() ? std::nullopt : std::optional<std::string>(level));
  reload();
  if (r && level.empty()) {  // the user's own file may still say one, as for set_pin
    const bool still = map == "levels"   ? cfg_.level_effort.contains(std::atoi(key.c_str()))
                       : map == "blocks" ? cfg_.block_effort.contains(key)
                       : key == "task"   ? !cfg_.task_effort.empty()
                                         : cfg_.role_effort.contains(key) && !cfg_.role_effort.at(key).empty();
    if (still) {
      r = project::write_config_value(s_.root, section, key, std::string());
      reload();
    }
  }
  report(r);
  s_.worker.reload_config();
}

// --- shared -----------------------------------------------------------------------------------

void AiLink::set_auto(bool on) {
  auto r = project::write_config_value(s_.root, "agents", "auto_approve", std::optional<std::string>(on ? "true" : "false"));
  reload();
  s_.worker.reload_config();
  (void)r;
}

void AiLink::set_agent_on(const char* role, bool on) {
  auto r = project::write_config_value(s_.root, "agents", role, std::optional<std::string>(on ? "true" : "false"));
  reload();
  s_.worker.reload_config();
  (void)r;
}

void AiLink::set_mode(const std::string& mode) {
  auto r = project::write_config_value(s_.root, "agents", "mode", std::optional<std::string>(mode));
  reload();
  s_.worker.reload_config();
  // Sync Claude Code subagents only when client = "claude" or .claude/agents/ already exists (ADR 0055).
  if (r && (cfg_.mcp_claude_only() || std::filesystem::exists(s_.root / ".claude" / "agents"))) (void)edit::write_claude_agents(s_.root, cfg_);
  report(r);
  start_scan();
}

void AiLink::fit_mcp_models() {
  auto text = base::read_file(s_.root / "karkas.toml");
  Result<std::string> out = text ? project::write_mcp_maps(*text, project::mcp_maps_from_api(cfg_)) : Result<std::string>(std::unexpected(text.error()));
  if (out) {
    auto w = base::write_file(s_.root / "karkas.toml", *out);
    if (w) {
      say(tr("The MCP models follow the API ones now"));
    } else {
      report(w);
    }
  } else {
    report(std::unexpected(out.error()));
  }
  reload();
  s_.worker.reload_config();
}

const std::vector<models::McpTurn>& AiLink::mcp_waiting() {
  if (s_.pulse - mcp_polled_ >= 1.0) {
    mcp_polled_ = s_.pulse;
    mcp_waiting_ = s_.root.empty() ? std::vector<models::McpTurn>{} : models::McpQueue(s_.root / ".karkas" / "mcp").waiting();
  }
  return mcp_waiting_;
}

std::string AiLink::other_ai_text(const std::string& was) const {
  const auto now = current_models(cfg_);
  return fmt::format(fmt::runtime(tr("This ticket was worked on by another AI ({}); the agents now go to {}.")), was,
                     now.empty() ? std::string("auto") : base::join(now, ", "));
}

}  // namespace kk::gui
