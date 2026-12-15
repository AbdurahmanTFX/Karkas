// Unified Settings -> AI page (ADR 0011, ADR 0024, ADR 0055):
//   1. Connections — auto-discovery of API keys, local LLM servers and MCP clients,
//      plus the list and editor of all connected AIs (both API and MCP).
//   2. By levels & blocks — assign any connected AI (API or MCP) to any tree level,
//      block, or agent role (mixing API and MCP across levels is supported).
//   3. MCP & launch — global routing mode, MCP client policy, headless auto-launch,
//      and manual .mcp.json configuration.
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
#include "kk/code/init.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/http.hpp"
#include "kk/llm/hub.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "widgets.hpp"

namespace kk::gui {
namespace {

const char* const kProviders[] = {"anthropic", "openai_compat", "mcp"};
const char* const kRoles[] = {"orchestrator", "architect", "navigator", "worker", "tester", "composer", "ask"};

const char* provider_name(const std::string& p) {
  if (p == "mcp") return tr("MCP client (external IDE / CLI)");
  return p == "openai_compat" ? tr("OpenAI-compatible API (DeepSeek, OpenAI, Gemini, Ollama, LM Studio...)")
                              : tr("Anthropic API (Claude)");
}

bool valid_tier_name(const std::string& n) {
  return !n.empty() && n.size() < 32 && std::all_of(n.begin(), n.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}

void copy_to(char* buf, std::size_t size, const std::string& s) {
  std::snprintf(buf, size, "%s", s.c_str());
}

// "level 2" / "block game" (Pin::by) in the interface language.
std::string by_text(const std::string& by) {
  if (by.starts_with("level ")) return fmt::format(fmt::runtime(tr("level {}")), by.substr(6));
  if (by.starts_with("block ")) return fmt::format(fmt::runtime(tr("block {}")), by.substr(6));
  return by;
}

// The Claude Code subagents of the tiers follow the APIs (ADR 0013), only in projects that use Claude Code.
void sync_claude_agents(const std::filesystem::path& root, const core::Config& cfg) {
  std::error_code ec;
  if (!cfg.mcp_claude_only() && !std::filesystem::is_directory(root / ".claude" / "agents", ec)) return;
  (void)code::write_claude_agents(root, cfg);
}

std::string localized_api_status(const llm::DiscoveredApi& a) {
  if (a.local) {
    if (a.ready) {
      return a.models.empty() ? std::string(tr("running (no models loaded yet)"))
                              : fmt::format(fmt::runtime(tr("running ({} models)")), a.models.size());
    }
    return a.installed ? std::string(tr("installed (server not running)")) : std::string(tr("not running"));
  }
  if (a.ready) return fmt::format(fmt::runtime(tr("{} is set")), a.api_key_env);
  return fmt::format(fmt::runtime(tr("{} is not set")), a.api_key_env);
}

std::string localized_health_text(const llm::AiHealth& h) {
  switch (h.state) {
    case llm::AiHealth::State::Ready:
      return h.summary;
    case llm::AiHealth::State::NoModels:
      return tr("No AI models configured in karkas.toml yet.");
    case llm::AiHealth::State::BadKeyVariable:
      return h.key_in_file ? fmt::format(fmt::runtime(tr("An API key is written in karkas.toml ([models.{}]): it was ignored. "
                                                           "Delete it, revoke it, and enter the variable's name.")),
                                         h.bad_key_tier)
                           : fmt::format(fmt::runtime(tr("api_key_env of [models.{}] is not a variable name.")), h.bad_key_tier);
    case llm::AiHealth::State::MissingKey:
      return fmt::format(fmt::runtime(tr("{} is not set in this environment.")), h.missing_env);
    case llm::AiHealth::State::HubLogin:
      return tr("Karkas AI is not logged in: log in below or run karkas login.");
    case llm::AiHealth::State::LocalUnreachable:
      return fmt::format(fmt::runtime(tr("Local server at {} did not respond.")), h.unreachable_url);
    case llm::AiHealth::State::UndefinedTier:
      return fmt::format(fmt::runtime(tr("Tier {} is used but has no [models.{}].")), h.undefined_tier, h.undefined_tier);
    case llm::AiHealth::State::McpNoClient:
      if (!h.unconnected_client.empty()) {
        return fmt::format(fmt::runtime(tr("{} is not connected to this project.")), llm::mcp_client_name(h.unconnected_client));
      }
      return h.detail.empty() ? std::string(tr("Configured MCP launcher was not found on PATH.")) : h.detail;
  }
  return h.summary;
}

}  // namespace

void Ui::reload_models() {
  auto c = core::load_config(root_);
  if (c) {
    cfg_ = std::move(*c);
    cfg_error_.clear();
    copy_to(mcp_launch_tmpl_buf_, sizeof mcp_launch_tmpl_buf_, cfg_.mcp_launch_template);
  } else {
    cfg_error_ = c.error().str();
  }
}

Ui::AiStatus Ui::ai_status() const {
  AiStatus s;
  const auto& h = ai_health_;
  using State = llm::AiHealth::State;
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
                                            : fmt::format(fmt::runtime(tr("MCP: {} not connected")), llm::mcp_client_name(h.unconnected_client));
  }
  return s;
}

void Ui::open_ai_settings() {
  show_settings_ = true;
  settings_page_ = 2;  // "AI"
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
    llm::DiscoverOptions opts;
    opts.project_root = root;
    opts.probe_local = true;
    opts.probe_timeout_ms = 350;
    auto res = llm::discover(opts);
    auto health = root.empty() ? llm::AiHealth{} : llm::check_ai_health(cfg, opts);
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

void Ui::connect_discovered_api(const llm::DiscoveredApi& api) {
  if (root_.empty()) return;
  auto r = llm::apply_api_preset(root_, api);
  if (!r) {
    ai_msg_ = r.error().message;
    ai_next_step_.clear();
    return;
  }
  ai_msg_ = fmt::format(fmt::runtime(tr("Connected {} ({} / {} / {})")), api.name, api.default_strong, api.default_medium,
                        api.default_cheap);
  if (!api.local && !api.ready && !api.api_key_env.empty()) {
    ai_next_step_ = fmt::format(fmt::runtime(tr("Export {} in your environment before running agents.")), api.api_key_env);
  } else if (api.local && !api.ready) {
    ai_next_step_ = fmt::format(fmt::runtime(tr("Start the local server at {} before running agents.")), api.base_url);
  } else {
    ai_next_step_.clear();
  }
  reload_models();
  sync_claude_agents(root_, cfg_);
  w_.reload_config();
  start_ai_scan();
}

void Ui::add_discovered_api(const llm::DiscoveredApi& api) {
  if (root_.empty()) return;
  std::string tier_name = api.preset_id;
  auto r = llm::add_api_tier(root_, tier_name, api);
  if (!r) {
    ai_msg_ = r.error().message;
    ai_next_step_.clear();
    return;
  }
  ai_msg_ = fmt::format(fmt::runtime(tr("Added [{}] ({}) — now selectable on any level or block")), tier_name, api.default_strong);
  ai_next_step_.clear();
  reload_models();
  sync_claude_agents(root_, cfg_);
  w_.reload_config();
  start_ai_scan();
}

void Ui::connect_discovered_mcp(const std::string& client_id, bool switch_mode) {
  if (root_.empty()) return;
  auto r = llm::connect_mcp_client(root_, client_id, {}, switch_mode);
  if (!r) {
    ai_msg_ = r.error().message;
    ai_next_step_.clear();
    return;
  }
  (void)code::write_agent_guide(root_, "AGENTS.md");
  reload_models();
  if (client_id == "claude") {
    (void)code::write_agent_guide(root_, "CLAUDE.md");
    (void)code::write_claude_agents(root_, cfg_);
  }
  w_.reload_config();
  ai_msg_ = client_id == "goose" ? fmt::format(fmt::runtime(tr("Added MCP [{}]: add the karkas extension to Goose by hand")), r->tier_name)
            : switch_mode
                ? fmt::format(fmt::runtime(tr("MCP server registered in {} and added as [{}]")), r->config_file.string(), r->tier_name)
                : fmt::format(fmt::runtime(tr("Added MCP [{}] ({}) — now selectable on any level or block")), r->tier_name,
                              r->config_file.string());
  ai_next_step_ = r->next_step;
  // A global config (Antigravity, Windsurf) holds one karkas entry: say which project lost it.
  if (auto p = r->summary.find(" (it replaced"); p != std::string::npos) ai_next_step_ = r->summary.substr(p + 2) + "\n" + ai_next_step_;
  start_ai_scan();
}

void Ui::set_mcp_client(const std::string& client) {
  if (root_.empty()) return;
  auto r = core::write_config_value(root_, "agents", "client", std::optional<std::string>(client));
  reload_models();
  if (r && client == "claude") (void)code::write_claude_agents(root_, cfg_);
  w_.reload_config();
  models_msg_ = r ? fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string()) : r.error().message;
  start_ai_scan();
}

void Ui::set_mcp_launch(const std::string& launch, const std::string& tmpl) {
  if (root_.empty()) return;
  auto r = core::write_config_value(root_, "agents", "launch",
                                    launch.empty() ? std::nullopt : std::optional<std::string>(launch));
  if (r && launch == "custom") {
    r = core::write_config_value(root_, "agents", "launch_template",
                                 tmpl.empty() ? std::nullopt : std::optional<std::string>(tmpl));
  }
  reload_models();
  w_.reload_config();
  models_msg_ = r ? fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string()) : r.error().message;
  start_ai_scan();
}

void Ui::fetch_form_models() {
  std::string url = api_url_;
  if (url.empty()) {
    api_fetch_msg_ = tr("Enter a server address first.");
    return;
  }
  const std::string typed(core::trim(api_env_));
  if (!typed.empty() && !core::is_env_var_name(typed)) {
    api_fetch_msg_ = tr("Enter the name of the key's environment variable first, not the key.");
    return;
  }
  std::string env = !typed.empty() ? typed : std::string(api_provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY");
  if (llm::is_local_url(url)) env.clear();
  auto st = std::make_shared<ModelFetchState>();
  api_fetch_ = st;
  api_fetching_ = true;
  api_fetch_msg_ = tr("Querying server...");
  auto alive = alive_;
  auto wake = wake_;
  std::thread([st, url, env, alive, wake]() {
    llm::CurlTransport http;
    auto r = llm::fetch_models(url, env, http, 2000);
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
  if (t == nullptr) return tier + " (" + tr("not defined") + ")";
  if (t->is_mcp()) {
    // "[MCP] mcp_agy · Antigravity", with the model it asks for and whether the client is connected (ADR 0056).
    const auto client = t->bound_client();
    std::string s = fmt::format("[MCP] {}  ·  {}", tier, client.empty() ? std::string(tr("any MCP client")) : llm::mcp_client_name(client));
    if (auto m = llm::mcp_tier_model(*t); !m.empty()) s += "  ·  " + m;
    if (!client.empty()) {
      for (const auto& c : ai_res_.clients) {
        if (c.id == client && !c.connected) s += std::string("  (") + tr("not connected") + ")";
      }
    }
    return s;
  }
  // Mode mcp: an API tier only names a strength, the MCP client answers its turns (ADR 0024).
  std::string s = std::string(cfg_.mcp() ? "[API→MCP] " : "[API] ") + tier + "  ·  " + t->model;
  if (!t->base_url.empty()) {
    auto host = t->base_url;
    if (auto p = host.find("://"); p != std::string::npos) host = host.substr(p + 3);
    if (auto p = host.find('/'); p != std::string::npos) host = host.substr(0, p);
    s += "  @ " + host;
  }
  return s;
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
            tier_label(name) + (usable ? "" : std::string("  — ") + tr("not a Claude model: switch MCP client to \"Any\""));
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
  int level = core::block_level(req_.scope) + 1;
  bool sel = !req_.selected.empty() && m.snap->block(req_.selected) != nullptr;
  auto short_tier = [&](const std::string& tier) -> std::string {
    const auto* t = cfg_.tier(tier);
    if (t == nullptr) return tier;
    return fmt::format("{} ({})", tier, (cfg_.mcp() || t->is_mcp()) ? "MCP" : "API");
  };
  std::string cur;
  if (sel) {
    auto p = cfg_.pin(req_.selected);
    cur = fmt::format("{}: {}", core::last_segment(req_.selected), p.tier.empty() ? std::string(tr("auto")) : short_tier(p.tier));
  } else {
    auto it = cfg_.levels.find(level);
    cur = fmt::format(fmt::runtime(tr("level {}: {}")), level, it == cfg_.levels.end() ? std::string(tr("by role")) : short_tier(it->second));
  }
  if (ui::icon_button("tb_model", Icon::Agent, tr("AI and method (API / MCP) for this level or the selected block"), false, cur.c_str())) {
    ImGui::OpenPopup("model_popup");
  }
  if (!ImGui::BeginPopup("model_popup")) return;
  ImGui::PushItemWidth(ImGui::GetFontSize() * 24);
  ui::panel_title(tr("AI AND METHOD"));
  ImGui::Spacing();
  if (cfg_.models.empty()) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 24);
    ui::muted("%s", tr("No AIs connected yet. Open AI settings below to connect an API or MCP client."));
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
  auto r = core::write_config_value(root_, written, key, tier.empty() ? std::nullopt : std::optional<std::string>(tier));
  reload_models();
  // Still pinned after erasing it from the project: the user file pins it; override with "".
  if (r && tier.empty() && section != "roles") {
    bool still = section == "levels" ? cfg_.levels.contains(std::atoi(key.c_str())) : cfg_.block_tiers.contains(key);
    if (still) {
      r = core::write_config_value(root_, written, key, std::string());
      reload_models();
    }
  }
  models_msg_ = r ? fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string()) : r.error().message;
  w_.reload_config();
  start_ai_scan();
}

// --- Unified Settings -> AI page ----------------------------------------------------------------

void Ui::settings_ai(const Model* m) {
  if (root_.empty()) {
    ui::muted("%s", tr("Open a project to configure AI."));
    return;
  }
  if (!cfg_error_.empty()) {
    ImGui::TextColored(theme::col(theme::kRed), "%s", cfg_error_.c_str());
    return;
  }
  if (!ai_scanned_once_ && !ai_scanning_) start_ai_scan();

  // Compact status bar at the top of Settings -> AI.
  {
    ImVec4 col = ai_health_.state == llm::AiHealth::State::Ready ? theme::col(theme::kGreen) : theme::col(theme::kOrange);
    Icon ic = ai_health_.state == llm::AiHealth::State::Ready ? Icon::Check : Icon::Warning;
    std::string mode_tag = cfg_.mcp() ? "MCP" : (cfg_.has_mcp_tier() ? "API + MCP" : "API");
    std::string st = ai_scanning_ ? std::string(tr("Scanning this computer for AI..."))
                                  : fmt::format("{}: {}", mode_tag, localized_health_text(ai_health_));
    ImGui::TextColored(col, "%s", with_icon(ic, st).c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(ai_scanning_);
    if (ui::icon_button("ai_rescan", Icon::Search, tr("Scan API keys, local LLM servers and installed MCP clients"), false, tr("Refresh"))) {
      start_ai_scan();
    }
    ImGui::EndDisabled();
  }
  if (!ai_msg_.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::Check, ai_msg_).c_str());
    if (!ai_next_step_.empty()) ui::muted("%s", ai_next_step_.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();

  if (ImGui::BeginTabBar("##ai_settings_tabs")) {
    if (ImGui::BeginTabItem((with_icon(Icon::Bolt, tr("Connections")) + "###ai_tab_conn").c_str())) {
      ImGui::Spacing();
      settings_ai_connections();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem((with_icon(Icon::Layers, tr("By levels & blocks")) + "###ai_tab_levels").c_str())) {
      ImGui::Spacing();
      settings_ai_levels(m);
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem((with_icon(Icon::Agent, tr("MCP & launch")) + "###ai_tab_mcp").c_str())) {
      ImGui::Spacing();
      settings_ai_mcp();
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  if (!models_msg_.empty()) {
    ImGui::Spacing();
    ui::muted("%s", models_msg_.c_str());
  }
}

// --- Tab 1: Connections (auto-discovery + connected API & MCP list + Add/Edit form) -------------

void Ui::settings_karkas_ai() {
  ImGui::SeparatorText("Karkas AI");
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("Karkas AI does the schema work (architect, orchestrator, navigators, adapt) on the Karkas Hub, so your own AI "
                     "and its limits go to the code only. Optional: everything works with your own AI too."));
  auto creds = llm::load_credentials();
  const bool logged_in = creds && !creds->access_token.empty();
  const std::string hub = cfg_.hub_url.empty() && logged_in ? creds->hub : cfg_.hub_url;
  {
    std::lock_guard lk(hub_login_->mu);
    if (hub_login_->waiting) {
      ImGui::TextColored(theme::col(theme::kYellow), "%s", fmt::format(fmt::runtime(tr("Open {} and enter the code {}")), hub_login_->verify_url,
                                                               hub_login_->user_code).c_str());
    } else if (!hub_login_->message.empty()) {
      ui::muted("%s", hub_login_->message.c_str());
    }
  }
  if (logged_in) {
    ImGui::TextColored(theme::col(theme::kGreen), "%s",
                       with_icon(Icon::Check, fmt::format(fmt::runtime(tr("Logged in{} at {}")), creds->user.empty() ? "" : " as " + creds->user, creds->hub)).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton(tr("Log out"))) {
      (void)llm::delete_credentials();
      std::lock_guard lk(hub_login_->mu);
      hub_login_->message = tr("Logged out.");
    }
  } else if (hub.empty()) {
    // Not open to everyone yet: the schema roles stay with the user's AI (the roles below).
    ImGui::TextColored(theme::col(theme::kYellow), "%s", with_icon(Icon::Lock, tr("Not available yet")).c_str());
    ui::muted("%s", tr("Until Karkas AI opens, your own AI does the schema work: choose it for the roles architect, orchestrator and "
                       "navigator below. A test Hub: karkas login --hub <url>."));
  } else {
    bool waiting = false;
    {
      std::lock_guard lk(hub_login_->mu);
      waiting = hub_login_->waiting;
    }
    ImGui::BeginDisabled(waiting);
    if (ImGui::Button(with_icon(Icon::Bolt, tr("Log in to Karkas AI")).c_str())) {
      auto st = hub_login_;
      auto alive = alive_;
      auto wake = wake_;
      {
        std::lock_guard lk(st->mu);
        st->waiting = true;
        st->message.clear();
      }
      std::thread([st, alive, wake, hub]() {
        llm::CurlTransport http;
        auto finish = [&](std::string msg) {
          std::lock_guard lk(st->mu);
          st->waiting = false;
          st->message = std::move(msg);
        };
        auto d = llm::start_device_login(http, hub, "karkas-gui");
        if (!d) return finish(d.error().message);
        {
          std::lock_guard lk(st->mu);
          st->user_code = d->user_code;
          st->verify_url = d->verify_url;
        }
        if (alive && alive->load() && wake) wake();
        const auto until = core::unix_now() + d->expires_s;
        while (core::unix_now() < until && alive && alive->load()) {
          std::this_thread::sleep_for(std::chrono::seconds(d->interval_s));
          auto r = llm::poll_device_login(http, hub, d->device_code);
          if (!r) return finish(r.error().message);
          if (!*r) continue;
          auto w = llm::save_credentials(**r);
          finish(w ? std::string(tr("Logged in.")) : w.error().message);
          if (alive && alive->load() && wake) wake();
          return;
        }
        finish(tr("The code expired: log in again."));
      }).detach();
    }
    ImGui::EndDisabled();
  }
  // Schema roles on Karkas AI: [models.karkas] and the roles that decide the schema.
  const auto* t = cfg_.tier("karkas");
  const bool on = t != nullptr && t->provider == "karkas_ai" && cfg_.roles.contains("orchestrator") && cfg_.roles.at("orchestrator") == "karkas";
  bool want = on;
  ImGui::BeginDisabled(hub.empty() && !on);
  const bool toggled = ImGui::Checkbox(tr("Schema by Karkas AI, code by my AI"), &want) && want != on;
  ImGui::EndDisabled();
  if (!hub.empty()) {
    ImGui::SameLine();
    ui::muted("%s", fmt::format(fmt::runtime(tr("(test Hub {})")), hub).c_str());
  }
  if (toggled) {
    if (want) {
      (void)core::write_config_value(root_, "models.karkas", "provider", std::string("karkas_ai"));
      (void)core::write_config_value(root_, "models.karkas", "model", std::string("schema"));
      for (const char* role : {"architect", "orchestrator", "navigator", "adapt"}) set_pin("roles", role, "karkas");
    } else {
      set_pin("roles", "architect", "strong");
      set_pin("roles", "orchestrator", "strong");
      set_pin("roles", "navigator", "medium");
      set_pin("roles", "adapt", "auto");
    }
    reload_models();
    w_.reload_config();
    start_ai_scan();
  }
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
}

void Ui::settings_ai_connections() {
  settings_karkas_ai();
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("Connect one or more AIs (API or MCP). Use \"+ Add\" to add several providers so you can assign "
                     "different AIs to different levels of the tree on the next tab. Keys are never stored in files."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  ImGui::Checkbox(tr("Show all supported providers and clients"), &ai_show_all_);
  ImGui::Spacing();

  // 1. Detected API providers.
  ImGui::SeparatorText(tr("Found on this computer — API"));
  int shown_apis = 0;
  if (ImGui::BeginTable("ai_apis", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn(tr("Provider"), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10);
    ImGui::TableSetupColumn(tr("Status"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tr("Models"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##act", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 14);
    for (const auto& a : ai_res_.apis) {
      if (!ai_show_all_ && !a.ready && !a.installed) continue;
      ++shown_apis;
      ImGui::PushID(a.preset_id.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(a.name.c_str());
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImVec4 c = a.ready ? theme::col(theme::kGreen) : (a.installed ? theme::col(theme::kOrange) : theme::col(theme::kTextMuted));
      ImGui::TextColored(c, "%s", with_icon(a.ready ? Icon::Check : (a.installed ? Icon::Warning : Icon::Dot), localized_api_status(a)).c_str());
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      std::string mdls = a.default_strong == a.default_cheap
                             ? a.default_strong
                             : fmt::format("{} / {}", a.default_strong, a.default_cheap);
      ui::muted("%s", mdls.c_str());
      ImGui::TableNextColumn();
      if (a.ready) ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
      if (ImGui::Button(tr("Use default"))) connect_discovered_api(a);
      if (a.ready) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Set strong / medium / cheap to this API"));
      ImGui::SameLine(0, 4);
      if (ImGui::Button(tr("+ Add"))) add_discovered_api(a);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Add as a named AI for per-level selection"));
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (shown_apis == 0) {
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", tr("No API keys or running local servers detected. Check \"Show all supported providers and clients\" or click \"Add AI\" below."));
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();

  // 2. Detected MCP clients.
  ImGui::SeparatorText(tr("Found on this computer — MCP clients"));
  if (ImGui::BeginTable("ai_clients", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn(tr("Client"), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 12);
    ImGui::TableSetupColumn(tr("Status"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##cact", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 14);
    for (const auto& c : ai_res_.clients) {
      bool always = c.id == "generic";
      if (!ai_show_all_ && !c.found && !c.connected && !always) continue;
      ImGui::PushID(c.id.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(c.id == "generic" ? tr("Any MCP client (.mcp.json)") : c.name.c_str());
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      if (c.connected) {
        ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::Check, tr("connected")).c_str());
      } else if (c.found) {
        ImGui::TextColored(theme::col(theme::kAccentSoft), "%s", c.status.c_str());
      } else {
        ui::muted("%s", c.id == "generic" ? tr("standard .mcp.json") : tr("not found"));
      }
      ImGui::TableNextColumn();
      if (c.found && !c.connected) ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
      if (ImGui::Button(tr("Use MCP"))) connect_discovered_mcp(c.id, true);
      if (c.found && !c.connected) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Register karkas MCP in this client, add as selectable AI, and switch project to MCP mode"));
      ImGui::SameLine(0, 4);
      if (ImGui::Button(tr("+ Add"))) connect_discovered_mcp(c.id, false);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Register karkas MCP and add as selectable AI for specific levels (keeps current API tiers)"));
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::Spacing();

  // 3. Connected AIs in this project ([models.*], both API and MCP).
  ImGui::SeparatorText(tr("Connected AIs in this project (API & MCP)"));
  if (cfg_.models.empty()) {
    ui::muted("%s", tr("No AI entries in karkas.toml yet. Connect one above or click \"Add AI\" below."));
  } else if (ImGui::BeginTable("apis", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn(tr("Name"));
    ImGui::TableSetupColumn(tr("Type"));
    ImGui::TableSetupColumn(tr("Model / Client"));
    ImGui::TableSetupColumn(tr("Key / Status"));
    ImGui::TableHeadersRow();
    for (const auto& [name, t] : cfg_.models) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if (ImGui::Selectable((name + "##api_" + name).c_str(), api_edit_ == name, ImGuiSelectableFlags_SpanAllColumns)) {
        start_api_edit(name);
      }
      ImGui::TableNextColumn();
      if (t.is_mcp()) {
        ImGui::TextColored(theme::col(theme::kAccentSoft), "MCP");
      } else {
        ui::muted("%s", t.provider == "openai_compat" ? "API (OpenAI)" : "API (Anthropic)");
      }
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(llm::tier_display_model(t).c_str());
      if (!t.base_url.empty()) {
        ImGui::SameLine();
        ui::muted("@ %s", t.base_url.c_str());
      }
      ImGui::TableNextColumn();
      if (t.is_mcp()) {
        // Connected = the client has karkas registered for this project (discovery, no network).
        const auto client = t.bound_client();
        const llm::DiscoveredClient* dc = client.empty() ? nullptr : ai_res_.find_client(client);
        if (dc != nullptr && !dc->connected) {
          ImGui::TextColored(theme::col(theme::kOrange), "%s", with_icon(Icon::Warning, tr("not connected")).c_str());
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Its turns wait for this client: click \"+ Add\" in its row above to register karkas there"));
        } else {
          ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::Check, client.empty() ? tr("any MCP client") : tr("connected")).c_str());
        }
      } else if (t.provider == "openai_compat" && llm::is_local_url(t.base_url)) {
        ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::Check, tr("local (no key)")).c_str());
      } else if (!t.key_env_error.empty()) {
        ImGui::TextColored(theme::col(theme::kRed), "%s", with_icon(Icon::Error, tr("bad key variable")).c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t.key_env_error.c_str());
      } else {
        const char* v = std::getenv(t.key_env().c_str());
        bool set = v != nullptr && *v != '\0';
        ImGui::TextColored(set ? theme::col(theme::kGreen) : theme::col(theme::kOrange), "%s", with_icon(set ? Icon::Check : Icon::Warning, t.key_env()).c_str());
      }
    }
    ImGui::EndTable();
  }
  if (api_edit_.empty() && ui::icon_button("api_add", Icon::Plus, tr("Add a custom API or MCP entry"), false, tr("Add AI"))) {
    start_api_edit("+");
  }
  if (!api_edit_.empty()) draw_api_form();
}

// --- Add / Edit AI form (supports Anthropic API, OpenAI-compatible API, and MCP client) ---------

void Ui::start_api_edit(const std::string& tier) {
  api_edit_ = tier;
  api_live_models_.clear();
  api_fetch_msg_.clear();
  api_fetching_ = false;
  api_fetch_.reset();
  const core::ModelTier* t = tier == "+" ? nullptr : cfg_.tier(tier);
  copy_to(api_name_, sizeof api_name_, tier == "+" ? "" : tier);
  copy_to(api_model_, sizeof api_model_, t ? llm::mcp_tier_model(*t) : "");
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
    const auto& presets = llm::provider_presets();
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

void Ui::draw_api_form() {
  bool is_new = api_edit_ == "+";
  const auto& presets = llm::provider_presets();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::BeginChild("api_form", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::TextUnformatted(is_new ? tr("New AI") : fmt::format(fmt::runtime(tr("AI \"{}\"")), api_edit_).c_str());
  if (const auto* t = is_new ? nullptr : cfg_.tier(api_edit_); t != nullptr && !t->key_env_error.empty()) {
    // The file's api_key_env was not taken (ADR 0057): Save writes the variable's name over it.
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kRed), "%s",
                       with_icon(Icon::Error, tr("karkas.toml has no valid key variable for this AI (it looked like the key "
                                                 "itself and was ignored). Enter the variable's name below and Save: the line in "
                                                 "the file is replaced. Revoke that key at the provider."))
                           .c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();
  if (ImGui::BeginTable("api_fields", 2, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 9);
    ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
    auto row = [](const char* k) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ui::muted("%s", k);
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1);
    };

    row(tr("Type"));
    if (ImGui::BeginCombo("##api_prov", provider_name(kProviders[api_provider_]))) {
      for (int i = 0; i < 3; i++) {
        if (ImGui::Selectable(provider_name(kProviders[i]), api_provider_ == i)) {
          if (i == 2 && api_provider_ != 2) api_model_[0] = '\0';  // an API model is no model of an MCP client
          api_provider_ = i;
          if (api_provider_ == 2 && api_mcp_client_[0] == '\0') copy_to(api_mcp_client_, sizeof api_mcp_client_, "generic");
        }
      }
      ImGui::EndCombo();
    }

    if (api_provider_ == 2) {
      // MCP client entry.
      row(tr("MCP client"));
      const std::string cur_id = api_mcp_client_[0] != '\0' ? std::string(api_mcp_client_) : std::string("generic");
      const std::string cur_label = llm::mcp_client_name(cur_id);
      if (ImGui::BeginCombo("##api_mcp_client", cur_label.c_str())) {
        for (const auto& k : llm::mcp_client_kinds()) {
          const auto* dc = ai_res_.find_client(k.id);
          std::string label = k.name;
          if (dc != nullptr && dc->connected) label += std::string("  ·  ") + tr("connected");
          if (ImGui::Selectable(label.c_str(), k.id == cur_id)) {
            copy_to(api_mcp_client_, sizeof api_mcp_client_, k.id);
            if (is_new && (api_name_[0] == '\0' || std::string_view(api_name_).starts_with("mcp_"))) {
              copy_to(api_name_, sizeof api_name_, "mcp_" + k.id);
            }
          }
        }
        ImGui::EndCombo();
      }
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TableNextColumn();
      ui::muted("%s", cur_id == "generic" ? tr("Its turns go to whichever MCP client asks first.")
                                          : fmt::format(fmt::runtime(tr("Its turns go only to {}.")), cur_label).c_str());
      row(tr("Name"));
      ImGui::BeginDisabled(!is_new);
      ImGui::InputTextWithHint("##api_name", "mcp_agy, mcp_cursor, mcp_claude...", api_name_, sizeof api_name_);
      ImGui::EndDisabled();
      row(tr("Model (optional)"));
      ImGui::InputTextWithHint("##api_model", tr("empty = the client's own model"), api_model_, sizeof api_model_);
    } else {
      // API entry (Anthropic or OpenAI-compatible).
      row(tr("Preset"));
      const char* preset_preview = api_preset_idx_ == 0 ? tr("Custom") : presets[static_cast<std::size_t>(api_preset_idx_ - 1)].name.c_str();
      if (ImGui::BeginCombo("##api_preset", preset_preview)) {
        if (ImGui::Selectable(tr("Custom"), api_preset_idx_ == 0)) api_preset_idx_ = 0;
        ImGui::Separator();
        for (std::size_t i = 0; i < presets.size(); ++i) {
          int idx = static_cast<int>(i + 1);
          if (ImGui::Selectable(presets[i].name.c_str(), api_preset_idx_ == idx)) {
            api_preset_idx_ = idx;
            api_provider_ = presets[i].provider == "openai_compat" ? 1 : 0;
            copy_to(api_url_, sizeof api_url_, presets[i].base_url);
            copy_to(api_env_, sizeof api_env_, presets[i].api_key_env);
            const auto* disc = ai_res_.find_api(presets[i].id);
            std::string mdl = (disc != nullptr && !disc->default_strong.empty()) ? disc->default_strong : presets[i].strong.model;
            copy_to(api_model_, sizeof api_model_, mdl);
            api_live_models_ = (disc != nullptr && disc->ready && !disc->models.empty()) ? disc->models : std::vector<std::string>{};
            api_fetch_msg_.clear();
            if (is_new && api_name_[0] == '\0') copy_to(api_name_, sizeof api_name_, presets[i].id);
          }
        }
        ImGui::EndCombo();
      }

      row(tr("Name"));
      ImGui::BeginDisabled(!is_new);
      ImGui::InputTextWithHint("##api_name", "strong, medium, cheap, local, deepseek...", api_name_, sizeof api_name_);
      ImGui::EndDisabled();

      std::vector<std::string> suggestions = api_live_models_;
      if (suggestions.empty() && api_preset_idx_ > 0) {
        const auto& p = presets[static_cast<std::size_t>(api_preset_idx_ - 1)];
        if (const auto* disc = ai_res_.find_api(p.id); disc != nullptr && !disc->models.empty()) {
          suggestions = disc->models;
        } else {
          suggestions = p.suggested_models;
        }
      } else if (suggestions.empty() && api_provider_ == 0) {
        if (const auto* anth = llm::find_provider_preset("anthropic")) suggestions = anth->suggested_models;
      }

      row(tr("Model"));
      if (!suggestions.empty()) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4);
        ImGui::InputTextWithHint("##api_model", suggestions.front().c_str(), api_model_, sizeof api_model_);
        ImGui::SameLine(0, 4);
        if (ImGui::BeginCombo("##api_models", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
          for (const auto& mdl : suggestions) {
            if (ImGui::Selectable(mdl.c_str(), mdl == api_model_)) copy_to(api_model_, sizeof api_model_, mdl);
          }
          ImGui::EndCombo();
        }
      } else {
        ImGui::InputTextWithHint("##api_model", "deepseek-chat, gpt-5, qwen3-coder...", api_model_, sizeof api_model_);
      }

      row(tr("Address"));
      if (api_provider_ == 1) {
        float btn_w = ImGui::GetFontSize() * 7.5f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - btn_w - 4);
        ImGui::InputTextWithHint("##api_url", "http://127.0.0.1:11434/v1", api_url_, sizeof api_url_);
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(api_fetching_ || api_url_[0] == '\0');
        if (ImGui::Button(tr("Fetch models"), ImVec2(btn_w, 0))) fetch_form_models();
        ImGui::EndDisabled();
      } else {
        ImGui::InputTextWithHint("##api_url", tr("empty = https://api.anthropic.com"), api_url_, sizeof api_url_);
      }
      if (!api_fetch_msg_.empty()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ui::muted("%s", api_fetch_msg_.c_str());
      }

      bool local_srv = api_provider_ == 1 && llm::is_local_url(api_url_);
      row(tr("Key variable"));
      std::string def = api_provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY";
      // The NAME of the variable that holds the key, never the key itself (ADR 0011, ADR 0057): a pasted key is
      // masked at once, refused, and never written or shown.
      const std::string env_in(core::trim(api_env_));
      const bool env_secret = core::looks_like_secret(env_in);
      const bool env_bad = !env_in.empty() && !core::is_env_var_name(env_in);
      ImGui::InputTextWithHint("##api_env", local_srv ? tr("not needed for local server") : (tr("empty = ") + def).c_str(),
                               api_env_, sizeof api_env_, env_secret ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TableNextColumn();
      if (env_bad) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(theme::col(theme::kRed), "%s",
                           with_icon(Icon::Error, env_secret ? tr("This looks like the API key itself. Enter the NAME of the environment "
                                                                  "variable that holds it (e.g. DEEPSEEK_API_KEY): the key stays in "
                                                                  "your environment and is never written to karkas.toml.")
                                                             : tr("A variable name: A-Z, 0-9 and _, not starting with a digit "
                                                                  "(e.g. MY_API_KEY)."))
                               .c_str());
        ImGui::PopTextWrapPos();
        if (env_secret && ImGui::SmallButton(tr("Clear"))) api_env_[0] = '\0';
      } else if (local_srv) {
        ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::Check, tr("Local server — no API key needed")).c_str());
      } else {
        std::string env = !env_in.empty() ? env_in : def;
        const char* v = std::getenv(env.c_str());
        if (v != nullptr && *v != '\0') {
          ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::Check, fmt::format(fmt::runtime(tr("{} is set")), env)).c_str());
        } else {
          ImGui::TextColored(theme::col(theme::kOrange), "%s",
                             with_icon(Icon::Warning, fmt::format(fmt::runtime(tr("{} is not set in this environment")), env)).c_str());
        }
      }
    }
    ImGui::EndTable();
  }
  ImGui::Spacing();
  std::string name = api_name_;
  bool name_ok = valid_tier_name(name) && (!is_new || cfg_.tier(name) == nullptr);
  const std::string key_env(core::trim(api_env_));
  const bool key_env_ok = api_provider_ == 2 || key_env.empty() || core::is_env_var_name(key_env);  // ADR 0057
  bool ok = name_ok && key_env_ok && (api_provider_ == 2 || api_model_[0] != '\0');  // an MCP tier needs no model (ADR 0056)
  ImGui::BeginDisabled(!ok);
  ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
  if (ImGui::Button(with_icon(Icon::Check, tr("Save")).c_str())) {
    std::string sec = "models." + name;
    auto put = [&](const char* key, const std::string& val) -> bool {
      auto r = core::write_config_value(root_, sec, key, val.empty() ? std::nullopt : std::optional<std::string>(val));
      if (!r) models_msg_ = r.error().message;
      return static_cast<bool>(r);
    };
    bool saved = false;
    if (api_provider_ == 2) {
      saved = put("provider", "mcp") && put("model", api_model_) && put("client", api_mcp_client_) && put("base_url", "") &&
              put("api_key_env", "");
    } else {
      saved = put("provider", kProviders[api_provider_]) && put("model", api_model_) && put("base_url", api_url_) &&
              put("api_key_env", key_env) && put("client", "");
    }
    if (saved) {
      models_msg_ = fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string());
      api_edit_.clear();
    }
    reload_models();
    sync_claude_agents(root_, cfg_);
    w_.reload_config();
    start_ai_scan();
  }
  ImGui::PopStyleColor();
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button(tr("Cancel"))) api_edit_.clear();
  if (!is_new) {
    // An AI that levels, blocks or roles still use cannot be removed.
    std::vector<std::string> users;
    for (const auto& [lv, t] : cfg_.levels) {
      if (t == api_edit_) users.push_back(fmt::format(fmt::runtime(tr("level {}")), lv));
    }
    for (const auto& [b, t] : cfg_.block_tiers) {
      if (t == api_edit_) users.push_back(b);
    }
    for (const auto& [r, t] : cfg_.roles) {
      if (t == api_edit_) users.push_back(r);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!users.empty());
    ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kRed));
    if (ImGui::Button(with_icon(Icon::Close, tr("Delete")).c_str())) {
      auto r = core::erase_config_section(root_, "models." + api_edit_);
      reload_models();
      sync_claude_agents(root_, cfg_);
      if (!r) models_msg_ = r.error().message;
      else if (cfg_.tier(api_edit_) != nullptr) models_msg_ = tr("it is also defined in ~/.config/karkas/config.toml");
      else models_msg_ = fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string());
      api_edit_.clear();
      w_.reload_config();
      start_ai_scan();
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (!users.empty()) {
      ImGui::SameLine();
      ui::muted("%s", fmt::format(fmt::runtime(tr("used by: {}")), core::join(users, ", ")).c_str());
    }
  }
  if (!name.empty() && !name_ok) {
    ImGui::TextColored(theme::col(theme::kRed), "%s", tr("name: a-z, 0-9, _ or -, not taken"));
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
}

// --- Tab 2: By levels, blocks & roles (choose ANY connected AI: API or MCP!) --------------------

void Ui::settings_ai_levels(const Model* m) {
  float combo_w = ImGui::GetFontSize() * 22;
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("Assign any connected AI — API or MCP — to each level of the tree, a specific block, or an agent role. "
                     "A block beats its level; a level beats the role. You can freely mix API and MCP across levels."));
  ImGui::PopTextWrapPos();
  if (cfg_.models.empty()) {
    ImGui::Spacing();
    ImGui::TextColored(theme::col(theme::kOrange), "%s",
                       with_icon(Icon::Warning, tr("No AIs connected yet. Add an API or MCP client on the Connections tab first.")).c_str());
  }
  if (cfg_.mcp()) {
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", tr("Global MCP mode: every turn goes through an MCP client; an API tier here only names the strength the client "
                       "is asked for (written to [mcp.levels] / [mcp.blocks] / [mcp.roles]). An MCP tier still goes only to its own "
                       "client."));
    ImGui::PopTextWrapPos();
  }
  // What the agents would trip over with this selection (the health check of the tiers in use, ADR 0056).
  if (ai_scanned_once_ && !ai_health_.issues.empty()) {
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    for (const auto& issue : ai_health_.issues) ImGui::TextColored(theme::col(theme::kOrange), "%s", with_icon(Icon::Warning, issue).c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();

  // Levels ([levels] or [mcp.levels])
  ImGui::SeparatorText(tr("By level of the tree"));
  int max_level = 2;
  std::map<int, std::vector<std::string>> at_level;
  if (m != nullptr && m->snap) {
    for (const auto& b : m->snap->blocks) {
      int lv = core::block_level(b.id);
      max_level = std::max(max_level, lv);
      at_level[lv].push_back(core::last_segment(b.id));
    }
  }
  for (const auto& [lv, t] : cfg_.levels) max_level = std::max(max_level, lv);
  max_level = std::min(16, max_level + ai_extra_levels_);
  if (ImGui::BeginTable("levels", 2, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, combo_w);
    for (int lv = 0; lv <= max_level; ++lv) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("Level {}")), lv).c_str());
      ImGui::SameLine();
      std::string what;
      if (lv == 0) {
        what = tr("the project: orchestrator, architect of the top level");
      } else {
        auto& names = at_level[lv];
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        if (names.empty()) {
          what = lv == 1 ? tr("top-level blocks") : tr("sub-blocks at this depth");
        } else {
          std::vector<std::string> shown(names.begin(), names.begin() + static_cast<long>(std::min<std::size_t>(names.size(), 5)));
          what = core::join(shown, ", ") + (names.size() > 5 ? fmt::format(" +{}", names.size() - 5) : "");
        }
      }
      ui::muted("%s", what.c_str());
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1);
      auto it = cfg_.levels.find(lv);
      std::string pick;
      if (tier_combo(("##lv" + std::to_string(lv)).c_str(), it == cfg_.levels.end() ? "" : it->second, tr("by role (default)"), &pick)) {
        set_pin("levels", std::to_string(lv), pick);
      }
    }
    ImGui::EndTable();
  }
  if (max_level < 16 && ui::icon_button("add_lvl", Icon::Plus, tr("Show another deeper tree level"), false, tr("Add level"))) {
    ++ai_extra_levels_;
  }
  ImGui::Spacing();

  // Blocks ([blocks] or [mcp.blocks]) — with inline "+ Pin block" picker inside Settings!
  ImGui::SeparatorText(tr("By block (with everything inside it)"));
  if (!cfg_.block_tiers.empty() && ImGui::BeginTable("blocks", 3, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, combo_w);
    ImGui::TableSetupColumn("x", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
    auto pins = cfg_.block_tiers;  // set_pin reloads cfg_
    for (const auto& [b, t] : pins) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      bool known = m == nullptr || !m->snap || m->snap->block(b) != nullptr;
      ImGui::TextUnformatted(b.c_str());
      if (!known) {
        ImGui::SameLine();
        ImGui::TextColored(theme::col(theme::kOrange), "%s", tr("(no such block)"));
      }
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1);
      std::string pick;
      if (tier_combo(("##bk" + b).c_str(), t, tr("as its level"), &pick)) set_pin("blocks", b, pick);
      ImGui::TableNextColumn();
      if (ui::icon_button(("bk_x" + b).c_str(), Icon::Close, tr("Remove"))) set_pin("blocks", b, "");
    }
    ImGui::EndTable();
  } else if (cfg_.block_tiers.empty()) {
    ui::muted("%s", tr("No block has its own AI override yet."));
  }
  if (m != nullptr && m->snap && !m->snap->blocks.empty() && !cfg_.models.empty()) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
    if (ImGui::BeginCombo("##pin_block", tr("+ Assign AI to a block..."))) {
      std::string def_tier = cfg_.models.begin()->first;
      for (const auto& b : m->snap->blocks) {
        if (cfg_.block_tiers.contains(b.id)) continue;
        if (ImGui::Selectable(b.id.c_str())) set_pin("blocks", b.id, def_tier);
      }
      ImGui::EndCombo();
    }
  }
  ImGui::Spacing();

  // Roles ([roles] or [mcp.roles])
  ImGui::SeparatorText(tr("By role (where nothing is pinned)"));
  if (ImGui::BeginTable("roles", 2, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("r", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, combo_w);
    for (const char* role : kRoles) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(role);
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1);
      auto it = cfg_.roles.find(role);
      std::string cur = it == cfg_.roles.end() || it->second == "auto" ? "" : it->second;
      std::string pick;
      if (tier_combo((std::string("##role_") + role).c_str(), cur, tr("auto (default)"), &pick)) {
        set_pin("roles", role, pick.empty() ? "auto" : pick);
      }
    }
    ImGui::EndTable();
  }
}

// --- Tab 3: MCP & Launch settings ---------------------------------------------------------------

void Ui::settings_ai_mcp() {
  ImGui::SeparatorText(tr("Agent routing mode"));
  ImGui::PushTextWrapPos(0);
  if (ImGui::RadioButton(tr("Per-tier: each level / block / role uses its own AI (API or MCP)"), !cfg_.mcp())) set_mode("api");
  ui::muted("%s", tr("Recommended: lets you use API models, MCP clients, or mix both across different levels of the tree."));
  ImGui::Spacing();
  if (ImGui::RadioButton(tr("Global MCP: send every agent turn through MCP"), cfg_.mcp())) set_mode("mcp");
  ui::muted("%s", tr("All turns go to the connected MCP client using the [mcp.*] maps; nothing is billed via API keys."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();

  ImGui::SeparatorText(tr("MCP client policy"));
  if (ImGui::RadioButton(tr("Any MCP client (Antigravity, Cursor, VS Code, Codex, Gemini CLI...)"), !cfg_.mcp_claude_only())) {
    set_mcp_client("any");
  }
  if (ImGui::RadioButton(tr("Claude Code (subagents karkas-<tier>)"), cfg_.mcp_claude_only())) {
    set_mcp_client("claude");
  }
  if (cfg_.mcp_claude_only() &&
      ui::icon_button("fit_mcp", Icon::Sliders, tr("Set the MCP models from the API ones: per level, role and block the Claude tier of the "
                                                   "same strength (the weakest API tier → cheap, the strongest → strong)"),
                      false, tr("Fit to the API models"))) {
    fit_mcp_models();
  }
  ImGui::Spacing();

  ImGui::SeparatorText(tr("Headless auto-launch"));
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("Optional: Karkas can start a headless CLI session automatically whenever an MCP turn is waiting."));
  ImGui::PopTextWrapPos();
  const char* launch_modes[] = {"", "claude", "codex", "gemini", "custom"};
  const char* launch_labels[] = {
      tr("Off (external MCP client serves turns)"),
      tr("Claude Code (claude -p)"),
      tr("Codex CLI (experimental)"),
      tr("Gemini CLI (experimental)"),
      tr("Custom command template"),
  };
  int cur_l = 0;
  for (int i = 0; i < 5; ++i) {
    if (cfg_.mcp_launch == launch_modes[i]) cur_l = i;
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 22);
  if (ImGui::BeginCombo("##mcp_launch", launch_labels[cur_l])) {
    for (int i = 0; i < 5; ++i) {
      if (ImGui::Selectable(launch_labels[i], cur_l == i)) {
        set_mcp_launch(launch_modes[i], mcp_launch_tmpl_buf_);
      }
    }
    ImGui::EndCombo();
  }
  if (cfg_.mcp_launch == "custom") {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 26);
    ImGui::InputTextWithHint("##launch_tmpl", "my-cli --mcp {mcp_config} --model {model} {prompt}", mcp_launch_tmpl_buf_,
                             sizeof mcp_launch_tmpl_buf_);
    ImGui::SameLine();
    if (ImGui::Button(tr("Apply"))) set_mcp_launch("custom", mcp_launch_tmpl_buf_);
  }
  ImGui::Spacing();

  ImGui::SeparatorText(tr("Manual MCP config (.mcp.json)"));
  std::string snip = llm::generic_mcp_snippet(root_);
  ui::copy_button("ai_copy_snip", snip);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::BeginChild("mcp_snip", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 8), ImGuiChildFlags_Borders);
  ImGui::TextUnformatted(snip.c_str());
  ImGui::EndChild();
  ImGui::PopStyleColor();
}

}  // namespace kk::gui
