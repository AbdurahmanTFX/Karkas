// AI discovery, connection (API & MCP), first-run setup wizard, and models per level/block
// (ADR 0011, ADR 0024, ADR 0055). Everything is written to <project>/karkas.toml
// ([models.*], [levels], [blocks], [roles], [agents]).
#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "i18n.hpp"
#include "kk/code/init.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/http.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "widgets.hpp"

namespace kk::gui {
namespace {

const char* const kProviders[] = {"anthropic", "openai_compat"};
const char* const kRoles[] = {"orchestrator", "architect", "navigator", "worker", "tester", "composer", "ask"};

const char* provider_name(const std::string& p) {
  return p == "openai_compat" ? tr("OpenAI-compatible (DeepSeek, OpenAI, Gemini, OpenRouter, Ollama, LM Studio...)")
                              : tr("Anthropic (Claude)");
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
    case llm::AiHealth::State::MissingKey:
      return fmt::format(fmt::runtime(tr("{} is not set in this environment.")), h.missing_env);
    case llm::AiHealth::State::LocalUnreachable:
      return fmt::format(fmt::runtime(tr("Local server at {} did not respond.")), h.unreachable_url);
    case llm::AiHealth::State::McpNoClient:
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

void Ui::open_ai_settings() {
  show_settings_ = true;
  settings_page_ = 2;  // "AI"
  start_ai_scan(false);
}

void Ui::start_ai_scan(bool open_wizard_if_unconfigured) {
  if (!ai_disc_) return;
  {
    std::lock_guard lk(ai_disc_->mu);
    if (ai_disc_->scanning) {
      if (open_wizard_if_unconfigured) ai_disc_->want_wizard = true;
      return;
    }
    ai_disc_->scanning = true;
    ai_disc_->want_wizard = open_wizard_if_unconfigured;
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
      bool want_wiz = ai_disc_->want_wizard;
      ai_disc_->want_wizard = false;
      if (want_wiz && persist_ && !root_.empty() && !ai_wizard_dismissed_ &&
          ai_health_.state != llm::AiHealth::State::Ready) {
        ai_wizard_open_ = true;
      }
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
  ai_wizard_open_ = false;
  ai_wizard_dismissed_ = true;
  start_ai_scan(false);
}

void Ui::connect_discovered_mcp(const std::string& client_id) {
  if (root_.empty()) return;
  auto r = llm::connect_mcp_client(root_, client_id);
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
  ai_msg_ = fmt::format(fmt::runtime(tr("MCP server registered in {}")), r->config_file.string());
  ai_next_step_ = r->next_step;
  ai_wizard_open_ = false;
  ai_wizard_dismissed_ = true;
  start_ai_scan(false);
}

void Ui::set_mcp_client(const std::string& client) {
  if (root_.empty()) return;
  auto r = core::write_config_value(root_, "agents", "client", std::optional<std::string>(client));
  reload_models();
  if (r && client == "claude") (void)code::write_claude_agents(root_, cfg_);
  w_.reload_config();
  models_msg_ = r ? fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string()) : r.error().message;
  start_ai_scan(false);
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
  start_ai_scan(false);
}

void Ui::fetch_form_models() {
  std::string url = api_url_;
  if (url.empty()) {
    api_fetch_msg_ = tr("Enter a server address first.");
    return;
  }
  std::string env = api_env_[0] != '\0' ? std::string(api_env_) : std::string(api_provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY");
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
  std::string s = tier + "  ·  " + t->model;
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
    ImGui::Separator();
    for (const auto& [name, t] : cfg_.models) {
      // Only Claude Code subagent mode restricts to Anthropic tiers (ADR 0055).
      bool usable = !cfg_.mcp() || !cfg_.mcp_claude_only() || !t.claude_model().empty();
      std::string label =
          tier_label(name) + (usable ? "" : std::string("  — ") + tr("not a Claude model: switch MCP client to \"Any\""));
      ImGui::BeginDisabled(!usable);
      if (ImGui::Selectable(label.c_str(), current == name)) {
        *out = name;
        changed = current != name;
      }
      ImGui::EndDisabled();
    }
    ImGui::EndCombo();
  }
  return changed;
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
}

std::string Ui::effective_model(const Model& m, const std::string& block) const {
  auto p = cfg_.pin(block);
  if (!p.tier.empty()) return fmt::format(fmt::runtime(tr("{} (pinned: {})")), p.tier, by_text(p.by));
  std::string role = "orchestrator";
  if (!block.empty() && block != "root") {
    const auto* b = m.snap->block(block);
    role = b != nullptr && b->kind == "group" ? "navigator" : "worker";
  }
  auto it = cfg_.roles.find(role);
  std::string t = it == cfg_.roles.end() ? "auto" : it->second;
  if (t == "auto") return fmt::format(fmt::runtime(tr("by size of the task (role {})")), role);
  return fmt::format(fmt::runtime(tr("{} (role {})")), t, role);
}

// --- toolbar chip -------------------------------------------------------------------------------

void Ui::draw_model_chip(const Model& m) {
  int level = core::block_level(req_.scope) + 1;
  bool sel = !req_.selected.empty() && m.snap->block(req_.selected) != nullptr;
  std::string cur;
  if (sel) {
    auto p = cfg_.pin(req_.selected);
    cur = fmt::format("{}: {}", core::last_segment(req_.selected), p.tier.empty() ? tr("auto") : p.tier.c_str());
  } else {
    auto it = cfg_.levels.find(level);
    cur = fmt::format(fmt::runtime(tr("level {}: {}")), level, it == cfg_.levels.end() ? tr("by role") : it->second.c_str());
  }
  if (ui::icon_button("tb_model", Icon::Agent, tr("Model and API for this level or the selected block"), false, cur.c_str())) {
    ImGui::OpenPopup("model_popup");
  }
  if (!ImGui::BeginPopup("model_popup")) return;
  ImGui::PushItemWidth(ImGui::GetFontSize() * 22);
  ui::panel_title(tr("MODEL AND API"));
  ImGui::Spacing();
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
  if (ImGui::Selectable(with_icon(Icon::Bolt, tr("Connect AI (auto-detect)...")).c_str())) open_ai_settings();
  if (ImGui::Selectable(with_icon(Icon::Gear, tr("All model settings...")).c_str())) {
    show_settings_ = true;
    settings_page_ = 3;
  }
  ImGui::PopItemWidth();
  ImGui::EndPopup();
}

// --- inspector ---------------------------------------------------------------------------------

void Ui::inspector_model(const Model& m, const std::string& block) {
  if (!ui::section((std::string(tr("MODEL")) + "###model").c_str())) return;
  auto bit = cfg_.block_tiers.find(block);
  std::string pick;
  ImGui::SetNextItemWidth(-1);
  if (tier_combo("##insp_model", bit == cfg_.block_tiers.end() ? "" : bit->second, tr("as its level"), &pick)) {
    set_pin("blocks", block, pick);
  }
  ui::muted("%s", fmt::format(fmt::runtime(tr("now: {}")), effective_model(m, block)).c_str());
}

// --- Settings page 2: AI auto-discovery & one-click connection (ADR 0055) -----------------------

void Ui::settings_ai(const Model* /*m*/) {
  if (root_.empty()) {
    ui::muted("%s", tr("Open a project to connect AI."));
    return;
  }
  if (!ai_scanned_once_ && !ai_scanning_) start_ai_scan(false);

  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("Karkas works with any AI — via API (DeepSeek, OpenAI, Gemini, OpenRouter, Ollama, LM Studio, Anthropic...) "
                     "or via MCP (Antigravity, Cursor, VS Code, Codex CLI, Gemini CLI, Claude Code...). "
                     "API keys stay in environment variables and are never written to files."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();

  // Project AI status + refresh button.
  {
    ImVec4 col = ai_health_.state == llm::AiHealth::State::Ready ? rgb(115, 201, 145) : rgb(240, 190, 60);
    Icon ic = ai_health_.state == llm::AiHealth::State::Ready ? Icon::Check : Icon::Warning;
    std::string st = ai_scanning_ ? std::string(tr("Scanning this computer for AI..."))
                                  : fmt::format("{}: {}", cfg_.mcp() ? "MCP" : "API", localized_health_text(ai_health_));
    ImGui::TextColored(col, "%s", with_icon(ic, st).c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(ai_scanning_);
    if (ui::icon_button("ai_rescan", Icon::Search, tr("Scan API keys, local LLM servers and installed MCP clients"), false, tr("Refresh"))) {
      start_ai_scan(false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox(tr("Show all"), &ai_show_all_);
  }

  if (!ai_msg_.empty()) {
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(rgb(115, 201, 145), "%s", with_icon(Icon::Check, ai_msg_).c_str());
    if (!ai_next_step_.empty()) ui::muted("%s", ai_next_step_.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();

  // 1. Discovered APIs (cloud keys + local servers).
  ImGui::SeparatorText(tr("Found on this computer — API"));
  int shown_apis = 0;
  if (ImGui::BeginTable("ai_apis", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn(tr("Provider"), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 11);
    ImGui::TableSetupColumn(tr("Status"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tr("Models"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##act", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10);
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
      ImVec4 c = a.ready ? rgb(115, 201, 145) : (a.installed ? rgb(240, 190, 60) : rgb(140, 140, 140));
      ImGui::TextColored(c, "%s", with_icon(a.ready ? Icon::Check : (a.installed ? Icon::Warning : Icon::Dot), localized_api_status(a)).c_str());
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      std::string mdls = a.default_strong == a.default_cheap
                             ? a.default_strong
                             : fmt::format("{} / {}", a.default_strong, a.default_cheap);
      ui::muted("%s", mdls.c_str());
      ImGui::TableNextColumn();
      if (a.ready) ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
      if (ImGui::Button(with_icon(Icon::Coins, tr("Connect API")).c_str(), ImVec2(-1, 0))) {
        connect_discovered_api(a);
      }
      if (a.ready) ImGui::PopStyleColor();
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (shown_apis == 0) {
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", tr("No API keys or running local servers detected. Check \"Show all\" to pick a provider manually, or add a custom endpoint in Models and API."));
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();

  // 2. Discovered MCP clients.
  ImGui::SeparatorText(tr("Found on this computer — MCP clients"));
  int shown_clients = 0;
  if (ImGui::BeginTable("ai_clients", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn(tr("Client"), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 13);
    ImGui::TableSetupColumn(tr("Status"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##cact", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10);
    for (const auto& c : ai_res_.clients) {
      bool always = c.id == "generic";
      if (!ai_show_all_ && !c.found && !c.connected && !always) continue;
      ++shown_clients;
      ImGui::PushID(c.id.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(c.id == "generic" ? tr("Any MCP client (.mcp.json)") : c.name.c_str());
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      if (c.connected) {
        ImGui::TextColored(rgb(115, 201, 145), "%s", with_icon(Icon::Check, tr("connected")).c_str());
      } else if (c.found) {
        ImGui::TextColored(rgb(130, 190, 255), "%s", c.status.c_str());
      } else {
        ui::muted("%s", c.id == "generic" ? tr("standard .mcp.json") : tr("not found"));
      }
      ImGui::TableNextColumn();
      if (c.found && !c.connected) ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
      const char* btn_label = c.connected ? tr("Reconnect MCP") : tr("Connect MCP");
      if (ImGui::Button(with_icon(Icon::Agent, btn_label).c_str(), ImVec2(-1, 0))) {
        connect_discovered_mcp(c.id);
      }
      if (c.found && !c.connected) ImGui::PopStyleColor();
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  (void)shown_clients;
  ImGui::Spacing();

  // Manual MCP snippet + jump to fine-grained Models and API page.
  if (ui::icon_button("ai_snippet_btn", Icon::Code, tr("Show standard JSON snippet for any MCP client"), ai_show_snippet_,
                      tr("Manual MCP config"))) {
    ai_show_snippet_ = !ai_show_snippet_;
  }
  ImGui::SameLine();
  if (ui::icon_button("ai_goto_models", Icon::Sliders, tr("Configure individual tiers, custom endpoints, and per-block models"), false,
                      tr("Advanced model settings..."))) {
    settings_page_ = 3;
  }
  if (ai_show_snippet_) {
    std::string snip = llm::generic_mcp_snippet(root_);
    ImGui::Spacing();
    ui::copy_button("ai_copy_snip", snip);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
    ImGui::BeginChild("mcp_snip", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 8), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted(snip.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();
  }
}

// --- First-run AI Setup Wizard (ADR 0055) -------------------------------------------------------

void Ui::draw_ai_wizard() {
  if (!ai_wizard_open_ || root_.empty()) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing,
                          ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.85f, ImGui::GetFontSize() * 44), 0), ImGuiCond_Appearing);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kSideBg));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::col(theme::kAccent));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
  bool open = ImGui::Begin((with_icon(Icon::Bolt, tr("Connect AI to this project")) + "###ai_wizard").c_str(), &ai_wizard_open_,
                           ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
  if (!ai_wizard_open_) ai_wizard_dismissed_ = true;
  if (!open) {
    ImGui::End();
    return;
  }
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    ai_wizard_open_ = false;
    ai_wizard_dismissed_ = true;
  }

  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(rgb(240, 190, 60), "%s", with_icon(Icon::Warning, localized_health_text(ai_health_)).c_str());
  ImGui::Spacing();
  ui::muted("%s", tr("Pick an AI detected on this computer to connect it in one click, or choose any provider/MCP client."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();

  bool any_found = false;
  for (const auto& a : ai_res_.apis) {
    if (!a.ready && !a.installed) continue;
    any_found = true;
    ImGui::PushID(("wiz_api_" + a.preset_id).c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(a.ready ? rgb(115, 201, 145) : rgb(240, 190, 60), "%s",
                       with_icon(a.ready ? Icon::Check : Icon::Warning, a.name).c_str());
    ImGui::SameLine();
    ui::muted("(%s)", localized_api_status(a).c_str());
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFontSize() * 10);
    if (a.ready) ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
    if (ImGui::Button(tr("Connect API"), ImVec2(-1, 0))) connect_discovered_api(a);
    if (a.ready) ImGui::PopStyleColor();
    ImGui::PopID();
  }
  for (const auto& c : ai_res_.clients) {
    if (!c.found || c.id == "generic") continue;
    any_found = true;
    ImGui::PushID(("wiz_mcp_" + c.id).c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(rgb(130, 190, 255), "%s", with_icon(Icon::Agent, c.name).c_str());
    ImGui::SameLine();
    ui::muted("(MCP)");
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFontSize() * 10);
    if (ImGui::Button(tr("Connect MCP"), ImVec2(-1, 0))) connect_discovered_mcp(c.id);
    ImGui::PopID();
  }

  if (!any_found) {
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", tr("Nothing was detected automatically. Choose a provider below or generate .mcp.json for your IDE/CLI:"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    for (const char* pid : {"deepseek", "openai", "gemini", "openrouter", "ollama", "anthropic"}) {
      if (auto api = llm::api_from_preset(pid)) {
        if (ImGui::Button(api->name.c_str())) connect_discovered_api(*api);
        ImGui::SameLine();
      }
    }
    ImGui::NewLine();
    if (ImGui::Button(with_icon(Icon::Agent, tr("Create .mcp.json (any MCP client)")).c_str())) {
      connect_discovered_mcp("generic");
    }
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  if (ImGui::Button(with_icon(Icon::Gear, tr("Open full AI settings")).c_str())) {
    ai_wizard_open_ = false;
    ai_wizard_dismissed_ = true;
    open_ai_settings();
  }
  ImGui::SameLine();
  if (ImGui::Button(tr("Later"))) {
    ai_wizard_open_ = false;
    ai_wizard_dismissed_ = true;
  }
  ImGui::End();
}

// --- Settings page 3: Models and API ------------------------------------------------------------

void Ui::start_api_edit(const std::string& tier) {
  api_edit_ = tier;
  api_live_models_.clear();
  api_fetch_msg_.clear();
  api_fetching_ = false;
  api_fetch_.reset();
  const core::ModelTier* t = tier == "+" ? nullptr : cfg_.tier(tier);
  copy_to(api_name_, sizeof api_name_, tier == "+" ? "" : tier);
  copy_to(api_model_, sizeof api_model_, t ? t->model : "");
  copy_to(api_url_, sizeof api_url_, t ? t->base_url : "");
  copy_to(api_env_, sizeof api_env_, t ? t->api_key_env : "");
  // Default new API to OpenAI-compatible (provider-neutral, ADR 0055).
  api_provider_ = (t == nullptr || t->provider == "openai_compat") ? 1 : 0;
  api_preset_idx_ = 0;
  if (t != nullptr) {
    const auto& presets = llm::provider_presets();
    for (std::size_t i = 0; i < presets.size(); ++i) {
      if (presets[i].provider == t->provider && presets[i].base_url == t->base_url) {
        api_preset_idx_ = static_cast<int>(i + 1);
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
  ImGui::TextUnformatted(is_new ? tr("New API") : fmt::format(fmt::runtime(tr("API \"{}\"")), api_edit_).c_str());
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

    // Provider preset quick-fill (ADR 0055).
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
          // Prefer discovered live model if available for this preset.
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

    row(tr("Provider"));
    if (ImGui::BeginCombo("##api_prov", provider_name(kProviders[api_provider_]))) {
      for (int i = 0; i < 2; i++) {
        if (ImGui::Selectable(provider_name(kProviders[i]), api_provider_ == i)) api_provider_ = i;
      }
      ImGui::EndCombo();
    }

    // Collect model suggestions: live fetched > discovered > selected preset > fallback.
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
    ImGui::InputTextWithHint("##api_env", local_srv ? tr("not needed for local server") : (tr("empty = ") + def).c_str(),
                             api_env_, sizeof api_env_);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
    if (local_srv) {
      ImGui::TextColored(rgb(115, 201, 145), "%s", with_icon(Icon::Check, tr("Local server — no API key needed")).c_str());
    } else {
      std::string env = api_env_[0] != '\0' ? api_env_ : def;
      const char* v = std::getenv(env.c_str());
      if (v != nullptr && *v != '\0') {
        ImGui::TextColored(rgb(115, 201, 145), "%s", with_icon(Icon::Check, fmt::format(fmt::runtime(tr("{} is set")), env)).c_str());
      } else {
        ImGui::TextColored(rgb(204, 167, 0), "%s",
                           with_icon(Icon::Warning, fmt::format(fmt::runtime(tr("{} is not set in this environment")), env)).c_str());
      }
    }
    ImGui::EndTable();
  }
  ImGui::Spacing();
  std::string name = api_name_;
  bool name_ok = valid_tier_name(name) && (!is_new || cfg_.tier(name) == nullptr);
  bool ok = name_ok && api_model_[0] != '\0';
  ImGui::BeginDisabled(!ok);
  ImGui::PushStyleColor(ImGuiCol_Button, theme::col(theme::kAccent));
  if (ImGui::Button(with_icon(Icon::Check, tr("Save")).c_str())) {
    std::string sec = "models." + name;
    auto put = [&](const char* key, const std::string& val) -> bool {
      auto r = core::write_config_value(root_, sec, key, val.empty() ? std::nullopt : std::optional<std::string>(val));
      if (!r) models_msg_ = r.error().message;
      return static_cast<bool>(r);
    };
    if (put("provider", kProviders[api_provider_]) && put("model", api_model_) && put("base_url", api_url_) &&
        put("api_key_env", api_env_)) {
      models_msg_ = fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string());
      api_edit_.clear();
    }
    reload_models();
    sync_claude_agents(root_, cfg_);
    w_.reload_config();
    start_ai_scan(false);
  }
  ImGui::PopStyleColor();
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button(tr("Cancel"))) api_edit_.clear();
  if (!is_new) {
    // An API that levels, blocks or roles still use cannot be removed.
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
    ImGui::PushStyleColor(ImGuiCol_Text, rgb(241, 110, 110));
    if (ImGui::Button(with_icon(Icon::Close, tr("Delete")).c_str())) {
      auto r = core::erase_config_section(root_, "models." + api_edit_);
      reload_models();
      sync_claude_agents(root_, cfg_);
      if (!r) models_msg_ = r.error().message;
      else if (cfg_.tier(api_edit_) != nullptr) models_msg_ = tr("it is also defined in ~/.config/karkas/config.toml");
      else models_msg_ = fmt::format(fmt::runtime(tr("saved to {}")), (root_ / "karkas.toml").string());
      api_edit_.clear();
      w_.reload_config();
      start_ai_scan(false);
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (!users.empty()) {
      ImGui::SameLine();
      ui::muted("%s", fmt::format(fmt::runtime(tr("used by: {}")), core::join(users, ", ")).c_str());
    }
  }
  if (!name.empty() && !name_ok) {
    ImGui::TextColored(rgb(241, 76, 76), "%s", tr("name: a-z, 0-9, _ or -, not taken"));
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
}

void Ui::settings_models(const Model* m) {
  if (root_.empty()) {
    ui::muted("%s", tr("Open a project to choose its models."));
    return;
  }
  if (!cfg_error_.empty()) {
    ImGui::TextColored(rgb(241, 76, 76), "%s", cfg_error_.c_str());
    return;
  }
  if (ui::icon_button("goto_ai_disc", Icon::Bolt, tr("Scan this computer for API keys, local servers and MCP clients"), false,
                      tr("Auto-detect and connect AI..."))) {
    open_ai_settings();
  }
  ImGui::Spacing();
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("Each part of the block tree can work with its own model and API. A block's own choice beats its "
                     "level; a level beats the role. Karkas never stores keys: an API reads its key from an environment "
                     "variable."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  float combo_w = ImGui::GetFontSize() * 20;

  // Where the agents' model answers come from (ADR 0024, ADR 0055).
  ImGui::SeparatorText(tr("Agents' model: API or MCP"));
  mode_switch("set_mode");
  ImGui::PushTextWrapPos(0);
  if (cfg_.mcp()) {
    ui::muted("%s", tr("MCP: the same agents (orchestrator, navigators, workers, testers) with the same prompts, tools and checks; "
                       "any connected MCP client answers their turns through kk_agent_next / kk_agent_act. "
                       "The maps below are those of mode MCP ([mcp.levels], [mcp.blocks], [mcp.roles])."));
    ImGui::Spacing();
    // MCP client policy: Any vs Claude Code subagents.
    ui::muted("%s", tr("MCP client:"));
    ImGui::SameLine();
    if (ImGui::RadioButton(tr("Any MCP client"), !cfg_.mcp_claude_only())) set_mcp_client("any");
    ImGui::SameLine();
    if (ImGui::RadioButton(tr("Claude Code (subagents)"), cfg_.mcp_claude_only())) set_mcp_client("claude");

    // Optional headless auto-launcher (ADR 0029, ADR 0055).
    ImGui::Spacing();
    ui::muted("%s", tr("Headless auto-launch:"));
    ImGui::SameLine();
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
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20);
    if (ImGui::BeginCombo("##mcp_launch", launch_labels[cur_l])) {
      for (int i = 0; i < 5; ++i) {
        if (ImGui::Selectable(launch_labels[i], cur_l == i)) {
          set_mcp_launch(launch_modes[i], mcp_launch_tmpl_buf_);
        }
      }
      ImGui::EndCombo();
    }
    if (cfg_.mcp_launch == "custom") {
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 24);
      ImGui::InputTextWithHint("##launch_tmpl", "my-cli --mcp {mcp_config} --model {model} {prompt}", mcp_launch_tmpl_buf_,
                               sizeof mcp_launch_tmpl_buf_);
      ImGui::SameLine();
      if (ImGui::Button(tr("Apply"))) set_mcp_launch("custom", mcp_launch_tmpl_buf_);
    }

    if (cfg_.mcp_claude_only() &&
        ui::icon_button("fit_mcp", Icon::Sliders, tr("Set the MCP models from the API ones: per level, role and block the Claude tier of the "
                                                     "same strength (the weakest API tier → cheap, the strongest → strong)"),
                        false, tr("Fit to the API models"))) {
      fit_mcp_models();
    }
  } else {
    ui::muted("%s", tr("API: Karkas calls the models of the APIs below itself (keys from the environment). The maps below are those of "
                       "mode API ([levels], [blocks], [roles]); mode MCP keeps its own."));
  }
  ImGui::PopTextWrapPos();
  ImGui::Spacing();

  // APIs ([models.*])
  ImGui::SeparatorText(tr("APIs and models"));
  if (cfg_.models.empty()) {
    ui::muted("%s", tr("No model tiers configured yet. Use \"Auto-detect and connect AI...\" above or click \"Add API\" below."));
  } else if (ImGui::BeginTable("apis", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn(tr("Name"));
    ImGui::TableSetupColumn(tr("Provider"));
    ImGui::TableSetupColumn(tr("Model"));
    ImGui::TableSetupColumn(tr("Key"));
    ImGui::TableHeadersRow();
    for (const auto& [name, t] : cfg_.models) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if (ImGui::Selectable((name + "##api_" + name).c_str(), api_edit_ == name, ImGuiSelectableFlags_SpanAllColumns)) {
        start_api_edit(name);
      }
      ImGui::TableNextColumn();
      ui::muted("%s", t.provider == "openai_compat" ? "OpenAI-compat" : "Anthropic");
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(t.model.c_str());
      if (!t.base_url.empty()) {
        ImGui::SameLine();
        ui::muted("@ %s", t.base_url.c_str());
      }
      ImGui::TableNextColumn();
      if (t.provider == "openai_compat" && llm::is_local_url(t.base_url)) {
        ImGui::TextColored(rgb(115, 201, 145), "%s", with_icon(Icon::Check, tr("local (no key)")).c_str());
      } else {
        const char* v = std::getenv(t.key_env().c_str());
        bool set = v != nullptr && *v != '\0';
        ImGui::TextColored(set ? rgb(115, 201, 145) : rgb(204, 167, 0), "%s", with_icon(set ? Icon::Check : Icon::Warning, t.key_env()).c_str());
      }
    }
    ImGui::EndTable();
  }
  if (api_edit_.empty() && ui::icon_button("api_add", Icon::Plus, tr("Add an API (another provider or model)"), false, tr("Add API"))) {
    start_api_edit("+");
  }
  if (!api_edit_.empty()) draw_api_form();
  ImGui::Spacing();

  // Levels ([levels])
  ImGui::SeparatorText(tr("By level of the tree"));
  int max_level = 1;
  std::map<int, std::vector<std::string>> at_level;
  if (m != nullptr && m->snap) {
    for (const auto& b : m->snap->blocks) {
      int lv = core::block_level(b.id);
      max_level = std::max(max_level, lv);
      at_level[lv].push_back(core::last_segment(b.id));
    }
  }
  for (const auto& [lv, t] : cfg_.levels) max_level = std::max(max_level, lv);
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
        std::vector<std::string> shown(names.begin(), names.begin() + static_cast<long>(std::min<std::size_t>(names.size(), 5)));
        what = core::join(shown, ", ") + (names.size() > 5 ? fmt::format(" +{}", names.size() - 5) : "");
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
  ImGui::Spacing();

  // Blocks ([blocks])
  ImGui::SeparatorText(tr("By block (with everything inside it)"));
  if (cfg_.block_tiers.empty()) {
    ui::muted("%s", tr("No block has its own model. Select a block and choose one in the toolbar or the inspector."));
  } else if (ImGui::BeginTable("blocks", 3, ImGuiTableFlags_SizingStretchProp)) {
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
        ImGui::TextColored(rgb(204, 167, 0), "%s", tr("(no such block)"));
      }
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1);
      std::string pick;
      if (tier_combo(("##bk" + b).c_str(), t, tr("as its level"), &pick)) set_pin("blocks", b, pick);
      ImGui::TableNextColumn();
      if (ui::icon_button(("bk_x" + b).c_str(), Icon::Close, tr("Remove"))) set_pin("blocks", b, "");
    }
    ImGui::EndTable();
  }
  ImGui::Spacing();

  // Roles ([roles])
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
  if (!models_msg_.empty()) {
    ImGui::Spacing();
    ui::muted("%s", models_msg_.c_str());
  }
}

}  // namespace kk::gui
