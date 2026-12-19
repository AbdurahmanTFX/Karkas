// The AIs of a project (ADR 0011, 0024, 0055): their state, the search for keys, servers and MCP clients on this
// computer, who works on a block or level, and the toolbar's menu for it. The pages are in ui_settings.cpp.
// Everything is written to <project>/karkas.toml.
#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <mutex>
#include <chrono>

#include "i18n.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/http.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "widgets.hpp"

namespace kk::gui {
namespace {

void copy_to(char* buf, std::size_t size, const std::string& s) {
  std::snprintf(buf, size, "%s", s.c_str());
}

// "level 2" / "block game" (Pin::by) in the interface language.
std::string by_text(const std::string& by) {
  if (by.starts_with("level ")) return fmt::format(fmt::runtime(tr("level {}")), by.substr(6));
  if (by.starts_with("block ")) return fmt::format(fmt::runtime(tr("block {}")), by.substr(6));
  return by;
}

}  // namespace

// The Claude Code subagents of the tiers follow the APIs (ADR 0013), only in projects that use Claude Code.
void Ui::sync_claude_agents(const std::filesystem::path& root, const project::Config& cfg) {
  std::error_code ec;
  if (!cfg.mcp_claude_only() && !std::filesystem::is_directory(root / ".claude" / "agents", ec)) return;
  (void)edit::write_claude_agents(root, cfg);
}

void Ui::ai_say(std::string text, std::string next) {
  ai_msg_ = std::move(text);
  ai_next_step_ = std::move(next);
  ai_failed_ = false;
}

void Ui::ai_result(const VoidResult& r) {
  ai_msg_ = r ? std::string() : r.error().message;  // what went well shows in the rows
  ai_next_step_.clear();
  ai_failed_ = !r;
}

void Ui::reload_models() {
  auto c = project::load_config(root_);
  if (c) {
    cfg_ = std::move(*c);
    cfg_error_.clear();
  } else {
    cfg_error_ = c.error().str();
  }
  models::DiscoverOptions d;
  d.project_root = root_;
  launch_clients_ = models::launch_clients(cfg_, d);
  launch_now_ = cfg_.has_mcp_tier() ? models::resolve_launch(cfg_, d) : std::string();
}

Ui::AiStatus Ui::ai_status() const {
  AiStatus s;
  const auto& h = ai_health_;
  using State = models::AiHealth::State;
  if (!ai_scanned_once_ || h.state == State::Ready) {
    // What the agents use (the health check looks at the tiers in [roles] / [levels] / [blocks]), not every entry.
    s.ready = true;
    s.text = ai_scanned_once_ && !h.summary.empty() ? h.summary : cfg_.mcp() ? "MCP" : cfg_.has_mcp_tier() ? "API + MCP" : "API";
    return s;
  }
  s.detail = h.detail;
  switch (h.state) {
    case State::NoModels: s.text = tr("AI: not configured"); break;
    case State::BadKeyVariable: s.text = h.key_in_file ? tr("AI: API key in karkas.toml!") : tr("AI: bad key variable"); break;
    case State::MissingKey: s.text = fmt::format(fmt::runtime(tr("AI: {} not set")), h.missing_env); break;
    case State::LocalUnreachable: s.text = tr("AI: local offline"); break;
    case State::HubLogin: s.text = tr("Karkas AI: log in"); break;
    case State::UndefinedTier: s.text = fmt::format(fmt::runtime(tr("AI: no [models.{}]")), h.undefined_tier); break;
    default:
      s.text = h.unconnected_client.empty() ? std::string(tr("MCP: no client connected"))
                                            : fmt::format(fmt::runtime(tr("MCP: {} not connected")), models::mcp_client_name(h.unconnected_client));
  }
  return s;
}

void Ui::open_ai_settings() {
  open_settings_window(true, SettingsPage::AiConnect);
  start_ai_scan();
}

void Ui::start_ai_scan() {
  if (!ai_disc_) return;
  {
    std::lock_guard lk(ai_disc_->mu);
    if (ai_disc_->scanning) return;
    ai_disc_->scanning = true;
  }
  ai_scanning_ = true;
  auto state = ai_disc_;
  auto alive = alive_;
  auto wake = wake_;
  auto root = root_;
  auto cfg = cfg_;
  std::thread([state, alive, wake, root, cfg]() {
    models::DiscoverOptions opts;
    opts.project_root = root;
    opts.probe_local = true;
    opts.probe_timeout_ms = 350;
    auto res = models::discover(opts);
    auto health = root.empty() ? models::AiHealth{} : models::check_ai_health(cfg, opts);
    {
      std::lock_guard lk(state->mu);
      state->result = std::move(res);
      state->health = std::move(health);
      state->has_result = true;
      state->scanning = false;
      ++state->serial;
    }
    if (alive && alive->load() && wake) wake();
  }).detach();
}

void Ui::poll_ai_scan() {
  if (ai_disc_) {
    std::lock_guard lk(ai_disc_->mu);
    ai_scanning_ = ai_disc_->scanning;
    if (ai_disc_->has_result && ai_disc_->serial != ai_disc_seen_) {
      ai_disc_seen_ = ai_disc_->serial;
      ai_res_ = ai_disc_->result;
      ai_health_ = ai_disc_->health;
      ai_scanned_once_ = true;
    }
  }
}

void Ui::poll_form_models() {
  if (api_fetch_) {
    std::lock_guard lk(api_fetch_->mu);
    if (api_fetch_->done) {
      api_fetching_ = false;
      if (!api_fetch_->error.empty()) {
        api_fetch_msg_ = api_fetch_->error;
      } else if (api_fetch_->models.empty()) {
        api_fetch_msg_ = tr("Server responded, but returned no models.");
      } else {
        api_live_models_ = api_fetch_->models;
        api_fetch_msg_ = fmt::format(fmt::runtime(tr("Loaded {} models from server")), api_live_models_.size());
        if (api_model_[0] == '\0') copy_to(api_model_, sizeof api_model_, api_live_models_.front());
      }
      api_fetch_.reset();
    }
  }
}

void Ui::connect_discovered_api(const models::DiscoveredApi& api) {
  if (root_.empty()) return;
  auto r = models::apply_api_preset(root_, api);
  if (!r) {
    ai_result(std::unexpected(r.error()));
    return;
  }
  ai_say(fmt::format(fmt::runtime(tr("Connected: {}")), api.name),
         !api.local && !api.ready && !api.api_key_env.empty() ? fmt::format(fmt::runtime(tr("Set {} and start Karkas again")), api.api_key_env)
         : api.local && !api.ready                            ? fmt::format(fmt::runtime(tr("Start the server at {}")), api.base_url)
                                                              : std::string());
  reload_models();
  sync_claude_agents(root_, cfg_);
  w_.reload_config();
  start_ai_scan();
}

void Ui::add_discovered_api(const models::DiscoveredApi& api) {
  if (root_.empty()) return;
  std::string tier_name = api.preset_id;
  auto r = models::add_api_tier(root_, tier_name, api);
  if (!r) {
    ai_result(std::unexpected(r.error()));
    return;
  }
  ai_say(fmt::format(fmt::runtime(tr("Connected: {}")), tier_name));
  reload_models();
  sync_claude_agents(root_, cfg_);
  w_.reload_config();
  start_ai_scan();
}

void Ui::connect_discovered_mcp(const std::string& client_id, bool switch_mode) {
  if (root_.empty()) return;
  auto r = models::connect_mcp_client(root_, client_id, {}, switch_mode);
  if (!r) {
    ai_result(std::unexpected(r.error()));
    return;
  }
  (void)edit::write_agent_guide(root_, "AGENTS.md");
  reload_models();
  if (client_id == "claude") {
    (void)edit::write_agent_guide(root_, "CLAUDE.md");
    (void)edit::write_claude_agents(root_, cfg_);
  }
  w_.reload_config();
  std::string next = client_id == "goose" ? std::string(tr("Add the karkas extension to Goose by hand")) : r->next_step;
  // A global config (Antigravity, Windsurf) holds one karkas entry: say which project lost it.
  if (auto p = r->summary.find(" (it replaced"); p != std::string::npos) next = r->summary.substr(p + 2) + "\n" + next;
  ai_say(fmt::format(fmt::runtime(tr("Connected: {}")), r->tier_name), std::move(next));
  start_ai_scan();
}

void Ui::disconnect_discovered_mcp(const std::string& client_id) {
  if (root_.empty()) return;
  auto r = models::disconnect_mcp_client(root_, client_id);
  if (!r) {
    ai_result(std::unexpected(r.error()));
    return;
  }
  reload_models();
  sync_claude_agents(root_, cfg_);
  w_.reload_config();
  ai_say(fmt::format(fmt::runtime(tr("Disconnected: {}")), models::mcp_client_name(client_id)), r->next_step);
  start_ai_scan();
}

void Ui::disconnect_discovered_api(const models::DiscoveredApi& api) {
  if (root_.empty()) return;
  auto r = models::disconnect_api(root_, api);
  if (!r) {
    ai_result(std::unexpected(r.error()));
    return;
  }
  reload_models();
  sync_claude_agents(root_, cfg_);
  w_.reload_config();
  ai_say(fmt::format(fmt::runtime(tr("Disconnected: {}")), api.name), r->next_step);
  start_ai_scan();
}

void Ui::set_mcp_client(const std::string& client) {
  if (root_.empty()) return;
  auto r = project::write_config_value(root_, "agents", "client", std::optional<std::string>(client));
  reload_models();
  if (r && client == "claude") (void)edit::write_claude_agents(root_, cfg_);
  w_.reload_config();
  ai_result(r);
  start_ai_scan();
}

void Ui::set_mcp_launch(bool on) {
  if (root_.empty()) return;
  // "auto" is what a project without the line does (ADR 0075, 0076); "off" is a choice and is written down. A client
  // or "custom" named in the file becomes "auto" or "off"; [agents] launch_template stays for the user's own command.
  auto r = project::write_config_value(root_, "agents", "launch",
                                    on ? std::nullopt : std::optional<std::string>("off"));
  reload_models();
  // The user's own file may say "off" for every project: then this project says "auto" itself.
  if (r && on && cfg_.mcp_launch.empty()) {
    r = project::write_config_value(root_, "agents", "launch", std::optional<std::string>("auto"));
    reload_models();
  }
  w_.reload_config();
  ai_result(r);
  start_ai_scan();
}

void Ui::fetch_form_models() {
  std::string url = api_url_;
  if (url.empty()) {
    api_fetch_msg_ = tr("Enter a server address first.");
    return;
  }
  const std::string typed(base::trim(api_env_));
  if (!typed.empty() && !project::is_env_var_name(typed)) {
    api_fetch_msg_ = tr("Enter the name of the variable, not the key");
    return;
  }
  std::string env = !typed.empty() ? typed : std::string(api_provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY");
  if (models::is_local_url(url)) env.clear();
  auto st = std::make_shared<ModelFetchState>();
  api_fetch_ = st;
  api_fetching_ = true;
  api_fetch_msg_ = tr("Querying server...");
  auto alive = alive_;
  auto wake = wake_;
  std::thread([st, url, env, alive, wake]() {
    const auto http = models::web_transport();
    auto r = models::fetch_models(url, env, *http, 2000);
    {
      std::lock_guard lk(st->mu);
      if (r) st->models = std::move(*r);
      else st->error = r.error().message;
      st->done = true;
    }
    if (alive && alive->load() && wake) wake();
  }).detach();
}

std::string Ui::tier_label(const std::string& tier) const {
  const auto* t = cfg_.tier(tier);
  if (t == nullptr) return tier + ", " + tr("not connected");
  if (t->is_mcp()) {
    // The client and whether it is connected (ADR 0056).
    const auto client = t->bound_client();
    std::string s = tier + " (MCP)";
    if (auto m = models::mcp_tier_model(*t); !m.empty()) s += "  " + m;
    if (const auto* c = client.empty() ? nullptr : ai_res_.find_client(client); c != nullptr && (!c->connected || !c->dead_command.empty())) s += std::string(", ") + tr("not connected");
    return s;
  }
  // Mode mcp: an API tier only names a strength, the MCP client answers its turns (ADR 0024).
  return tier + (cfg_.mcp() ? " (MCP)" : "") + (t->model.empty() || t->model == tier ? "" : "  " + t->model);
}

bool Ui::tier_combo(const char* id, const std::string& current, const char* none_label, std::string* out) {
  bool changed = false;
  std::string preview = current.empty() ? none_label : tier_label(current);
  if (ImGui::BeginCombo(id, preview.c_str())) {
    if (ImGui::Selectable(none_label, current.empty())) {
      *out = "";
      changed = !current.empty();
    }
    bool has_mcp = false;
    bool has_api = false;
    for (const auto& [_, t] : cfg_.models) {
      if (t.is_mcp()) has_mcp = true;
      else has_api = true;
    }
    auto draw_group = [&](bool want_mcp) {
      for (const auto& [name, t] : cfg_.models) {
        if (t.is_mcp() != want_mcp) continue;
        // Both MCP tiers and API tiers are selectable; only Claude Code subagent mode restricts to Claude models.
        bool usable = !cfg_.mcp() || !cfg_.mcp_claude_only() || t.is_mcp() || !t.claude_model().empty();
        std::string label =
            tier_label(name) + (usable ? "" : std::string(", ") + tr("not a Claude model"));
        ImGui::BeginDisabled(!usable);
        if (ImGui::Selectable(label.c_str(), current == name)) {
          *out = name;
          changed = current != name;
        }
        ImGui::EndDisabled();
      }
    };
    if (has_mcp) {
      ImGui::Separator();
      draw_group(true);
    }
    if (has_api) {
      ImGui::Separator();
      draw_group(false);
    }
    ImGui::EndCombo();
  }
  return changed;
}

std::string Ui::effective_model(const Model& m, const std::string& block) const {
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

// --- Schema toolbar chip: pick AI & method (API / MCP) for this level or selected block ---------

void Ui::draw_model_chip(const Model& m) {
  int level = project::block_level(req_.scope) + 1;
  bool sel = !req_.selected.empty() && m.snap->block(req_.selected) != nullptr;
  auto short_tier = [&](const std::string& tier) -> std::string {
    const auto* t = cfg_.tier(tier);
    if (t == nullptr) return tier;
    return fmt::format("{} ({})", tier, (cfg_.mcp() || t->is_mcp()) ? "MCP" : "API");
  };
  std::string cur;
  if (sel) {
    auto p = cfg_.pin(req_.selected);
    cur = fmt::format(fmt::runtime(tr("AI: {}")), p.tier.empty() ? std::string(tr("auto")) : short_tier(p.tier));
  } else {
    auto it = cfg_.levels.find(level);
    cur = fmt::format(fmt::runtime(tr("AI: {}")), it == cfg_.levels.end() ? std::string(tr("auto")) : short_tier(it->second));
  }
  if (ui::icon_button("tb_model", Icon::Agent, ui::tip(cur.c_str(), tr("Which AI works here")).c_str())) {
    ImGui::OpenPopup("model_popup");
  }
  ui::menu_under(true);
  if (!ImGui::BeginPopup("model_popup")) return;
  ImGui::PushItemWidth(ImGui::GetFontSize() * 24);
  ui::panel_title(tr("Who works here"));
  ImGui::Spacing();
  if (cfg_.models.empty()) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 24);
    ui::muted("%s", tr("No AI connected yet"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
  }
  ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("Level {}: every block at this depth")), level).c_str());
  auto lit = cfg_.levels.find(level);
  std::string pick;
  if (tier_combo("##lvl", lit == cfg_.levels.end() ? "" : lit->second, tr("by role (default)"), &pick)) {
    set_pin("levels", std::to_string(level), pick);
  }
  if (sel) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("Block {} and everything inside it")), req_.selected).c_str());
    auto bit = cfg_.block_tiers.find(req_.selected);
    if (tier_combo("##blk", bit == cfg_.block_tiers.end() ? "" : bit->second, tr("as its level"), &pick)) {
      set_pin("blocks", req_.selected, pick);
    }
    ui::muted("%s", fmt::format(fmt::runtime(tr("now: {}")), effective_model(m, req_.selected)).c_str());
  }
  ImGui::Spacing();
  ImGui::Separator();
  if (ImGui::Selectable(with_icon(Icon::Gear, tr("AI settings...")).c_str())) open_ai_settings();
  ImGui::PopItemWidth();
  ImGui::EndPopup();
}

void Ui::set_pin(const std::string& section, const std::string& key, const std::string& tier) {
  // The maps of the active mode: [levels] or [mcp.levels] (ADR 0024).
  const std::string written = cfg_.map_section(section);
  auto r = project::write_config_value(root_, written, key, tier.empty() ? std::nullopt : std::optional<std::string>(tier));
  reload_models();
  // Still pinned after erasing it from the project: the user file pins it; override with "".
  if (r && tier.empty() && section != "roles") {
    bool still = section == "levels" ? cfg_.levels.contains(std::atoi(key.c_str())) : cfg_.block_tiers.contains(key);
    if (still) {
      r = project::write_config_value(root_, written, key, std::string());
      reload_models();
    }
  }
  ai_result(r);
  w_.reload_config();
  start_ai_scan();
}

// --- one AI: what its dialog (ui_settings.cpp) starts with ----------------------------------------

void Ui::start_api_edit(const std::string& tier) {
  api_edit_ = tier;
  api_live_models_.clear();
  api_fetch_msg_.clear();
  api_fetching_ = false;
  api_fetch_.reset();
  const project::ModelTier* t = tier == "+" ? nullptr : cfg_.tier(tier);
  copy_to(api_name_, sizeof api_name_, tier == "+" ? "" : tier);
  copy_to(api_model_, sizeof api_model_, t ? models::mcp_tier_model(*t) : "");
  copy_to(api_url_, sizeof api_url_, t ? t->base_url : "");
  copy_to(api_env_, sizeof api_env_, t ? t->api_key_env : "");
  copy_to(api_mcp_client_, sizeof api_mcp_client_, t ? t->mcp_client : "");
  if (t == nullptr) {
    api_provider_ = 1;  // default new entry: OpenAI-compatible API
  } else if (t->is_mcp()) {
    api_provider_ = 2;
  } else {
    api_provider_ = t->provider == "openai_compat" ? 1 : 0;
  }
  api_preset_idx_ = 0;
  if (t != nullptr && !t->is_mcp()) {
    const auto& presets = models::provider_presets();
    for (std::size_t i = 0; i < presets.size(); ++i) {
      if (presets[i].provider == t->provider && presets[i].base_url == t->base_url) {
        api_preset_idx_ = static_cast<int>(i + 1);
        // The file's value was not taken (a key pasted there, ADR 0057): offer the preset's variable, Save fixes the file.
        if (!t->key_env_error.empty()) copy_to(api_env_, sizeof api_env_, presets[i].api_key_env);
        break;
      }
    }
  }
}

}  // namespace kk::gui
