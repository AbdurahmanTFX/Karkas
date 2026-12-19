// The settings window (docs/adr/0071): the pages at the left, groups of rows at the right. The AI has three of
// them — what is connected, who works where, MCP (ADR 0011, 0024, 0055) — all written to karkas.toml of the project.
#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <span>
#include <thread>

#include "anim.hpp"
#include "dialog_fit.hpp"
#include "i18n.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/http.hpp"
#include "kk/models/hub.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#include "settings_pages.hpp"
#include "settings_ui.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "ui_common.hpp"
#include "widgets.hpp"

namespace kk::gui {

namespace {

const char* const kProviders[] = {"anthropic", "openai_compat", "mcp"};

struct RoleText {
  const char* id;
  const char* name;
  const char* does;
};
constexpr RoleText kRoles[] = {
    {"orchestrator", "Orchestrator", "decides which block a task goes to"},
    {"architect", "Architect", "designs the schema"},
    {"navigator", "Navigator", "finds the block inside a group"},
    {"worker", "Worker", "writes the code of a block"},
    {"tester", "Tester", "writes the tests of a block"},
    {"composer", "Composer", "wires the blocks into the program"},
    {"repair", "Repair", "makes the whole project build again"},
    {"builder", "Builder", "writes a small project as a whole"},
    {"ask", "Answers", "answers questions about a block"},
};

template <std::size_t N>
void copy_text(char (&buf)[N], const std::string& s) {
  std::snprintf(buf, N, "%s", s.c_str());
}

bool valid_tier_name(const std::string& n) {
  return !n.empty() && n.size() < 32 && std::all_of(n.begin(), n.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}

// What an API found on this computer says of itself, as the quiet line of its row.
std::string api_note(const models::DiscoveredApi& a) {
  if (a.local) {
    if (!a.ready) return a.installed ? tr("the server is not running") : tr("not installed");
    return a.models.empty() ? std::string(tr("no models loaded")) : base::join(a.models, ", ");
  }
  return fmt::format(fmt::runtime(a.ready ? tr("{} is set") : tr("{} is not set")), a.api_key_env);
}

std::string health_text(const models::AiHealth& h, bool launcher) {
  switch (h.state) {
    case models::AiHealth::State::Ready: return tr("Ready to work");
    case models::AiHealth::State::NoModels: return tr("No AI connected yet");
    case models::AiHealth::State::BadKeyVariable:
      return fmt::format(fmt::runtime(h.key_in_file ? tr("karkas.toml holds a key in [models.{}]: delete it and enter the name of the variable")
                                                    : tr("api_key_env of [models.{}] is not a variable name.")),
                         h.bad_key_tier);
    case models::AiHealth::State::MissingKey: return fmt::format(fmt::runtime(tr("{} is not set")), h.missing_env);
    case models::AiHealth::State::HubLogin: return tr("Log in to Karkas AI");
    case models::AiHealth::State::LocalUnreachable: return fmt::format(fmt::runtime(tr("Local server at {} did not respond.")), h.unreachable_url);
    case models::AiHealth::State::UndefinedTier: return fmt::format(fmt::runtime(tr("{} is chosen somewhere but not connected")), h.undefined_tier);
    case models::AiHealth::State::McpNoClient:
      if (!h.unconnected_client.empty()) return fmt::format(fmt::runtime(tr("{} is not connected to this project.")), models::mcp_client_name(h.unconnected_client));
      // With a launcher the detail says what it lacks; without one no client knows this project.
      return launcher ? h.detail : std::string(tr("No MCP client is connected to this project"));
  }
  return h.summary;
}

std::string host_of(std::string url) {
  if (auto p = url.find("://"); p != std::string::npos) url.erase(0, p + 3);
  if (auto p = url.find('/'); p != std::string::npos) url.erase(p);
  return url;
}

}  // namespace

// --- the window -------------------------------------------------------------------------------------------

void Ui::draw_settings_window(const Model* m) {
  if (!show_settings_) return;
  const float em = ImGui::GetFontSize();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.94f, em * 66), std::min(vp->WorkSize.y * 0.92f, em * 46)), ImGuiCond_Appearing);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kSideBg));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::kBorderStrong);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
  const bool open = ImGui::Begin((std::string(project_page(settings_page_) ? tr("Project") : tr("Settings")) + "###settings_window").c_str(), nullptr,
                                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                                     ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  if (!open) {
    ImGui::End();
    return;
  }
  // Soft shadow around the window.
  const ImVec2 a = ImGui::GetWindowPos();
  const ImVec2 size = ImGui::GetWindowSize();
  const ImVec2 b(a.x + size.x, a.y + size.y);
  auto* under = ImGui::GetBackgroundDrawList(ImGui::GetWindowViewport());
  for (int i = 1; i <= 8; ++i) {
    const float d = static_cast<float>(i) * 2.0f;
    under->AddRect(ImVec2(a.x - d, a.y - d + 4), ImVec2(b.x + d, b.y + d + 4), theme::shade(40 - i * 4), 10 + d, 0, 2.0f);
  }
  if (api_edit_.empty() && !keys::listening() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape) &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
    show_settings_ = false;
  }

  // The pages: the program's, or the project's (ADR 0082). The AI's three stand under its name.
  struct Page {
    SettingsPage page;
    Icon icon;
    const char* name;
    const char* head;  // a heading over it
  };
  const bool project = project_page(settings_page_);
  (project ? project_page_ : program_page_) = settings_page_;
  const std::array<Page, 4> program_pages = {{{SettingsPage::Look, Icon::Eye, "Appearance", nullptr},
                                              {SettingsPage::Schema, Icon::Schema, "Schema", nullptr},
                                              {SettingsPage::Keys, Icon::Keyboard, "Keys", nullptr},
                                              {SettingsPage::Guide, Icon::Book, "Reference", "Help"}}};
  std::vector<Page> project_pages = {{SettingsPage::ProjectAbout, Icon::Info, "About the project", nullptr}};
  if (!notes_) project_pages.push_back({SettingsPage::ProjectBuild, Icon::Hammer, "Build, run and tests", nullptr});
  project_pages.push_back({SettingsPage::AiConnect, Icon::Link, "Connections", "AI"});
  project_pages.push_back({SettingsPage::AiWho, Icon::Layers, "Who works where", nullptr});
  project_pages.push_back({SettingsPage::AiMcp, Icon::Agent, "MCP", nullptr});
  const std::span<const Page> pages = project ? std::span<const Page>(project_pages) : std::span<const Page>(program_pages);
  const char* window_name = project ? tr("Project") : tr("Settings");
  const bool narrow = size.x < em * 44;
  const float list_w = std::round(narrow ? em * 3.4f : em * 15);
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, ImVec2(a.x + list_w, b.y), ImGui::GetColorU32(theme::col(theme::kHeaderBg)), 10.0f, ImDrawFlags_RoundCornersLeft);
  dl->AddLine(ImVec2(a.x + list_w, a.y), ImVec2(a.x + list_w, b.y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  float y = a.y + std::round(em * 1.2f);
  if (!narrow) {
    dl->AddText(theme::title_font(), em * 1.1f, ImVec2(a.x + em * 1.2f, y), ImGui::GetColorU32(theme::col(theme::kText)), window_name);
    // The project window says whose it is.
    if (project && !root_.empty()) {
      dl->AddText(ImVec2(a.x + em * 1.2f, y + std::round(em * 1.6f)), ImGui::GetColorU32(theme::col(theme::kTextFaint)),
                  ui::ellipsize(root_.filename().string(), list_w - em * 2).c_str());
      y += std::round(em * 1.4f);
    }
  }
  y += std::round(em * 2.2f);
  const char* title = "";
  for (const auto& p : pages) {
    if (p.head != nullptr) {
      y += std::round(em * 0.9f);
      if (!narrow) {
        dl->AddText(theme::heading_font(), em * 0.9f, ImVec2(a.x + em * 1.2f, y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), tr(p.head));
        y += std::round(em * 1.7f);
      }
    }
    const float h = std::round(em * 2.3f);
    const ImVec2 ra(a.x + std::round(em * 0.5f), y);
    const ImVec2 rb(a.x + list_w - std::round(em * 0.5f), y + h);
    ImGui::SetCursorScreenPos(ra);
    ImGui::PushID(static_cast<int>(p.page));
    if (ImGui::InvisibleButton("page", ImVec2(rb.x - ra.x, h))) settings_page_ = p.page;
    ui::hand_on_hover();
    const bool on = settings_page_ == p.page;
    ui::row_highlight(dl, ImGui::GetItemID(), ra, rb, ImGui::IsItemHovered(), on);
    if (narrow && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr(p.name));
    const float ty = y + std::round((h - em) * 0.5f);
    dl->AddText(ImVec2(ra.x + em * 0.7f, ty), ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kTextMuted)), icon(p.icon));
    if (!narrow) {
      dl->AddText(ImVec2(ra.x + em * 2.5f, ty), ImGui::GetColorU32(theme::col(on ? theme::kText : theme::kTextMuted)),
                  ui::ellipsize(tr(p.name), rb.x - ra.x - em * 3).c_str());
    }
    ImGui::PopID();
    if (on) title = tr(p.name);
    y += h + 2;
  }

  // The page: its name, what is said of it, and the rows. Every page has its own scroll.
  const float head = std::round(em * 4.2f);
  const float px = std::round(em * (narrow ? 1.2f : 2.0f));
  const ImVec2 o(a.x + list_w + 1, a.y);
  dl->AddText(theme::title_font(), em * 1.45f, ImVec2(o.x + px, o.y + std::round((head - em * 1.45f) * 0.5f)), ImGui::GetColorU32(theme::col(theme::kText)), title);
  const float cross = ui::icon_button_width(Icon::Close, nullptr);
  // The place between the name and the cross is the handle of the window.
  ImGui::SetCursorScreenPos(ImVec2(a.x, a.y));
  const bool ai = settings_page_ == SettingsPage::AiConnect || settings_page_ == SettingsPage::AiWho || settings_page_ == SettingsPage::AiMcp;
  float right = b.x - std::round(em * 1.0f) - cross;
  ImGui::SetCursorScreenPos(ImVec2(right, o.y + std::round((head - ImGui::GetFrameHeight()) * 0.5f)));
  if (ui::icon_button("close_settings", Icon::Close, nullptr)) show_settings_ = false;
  if (ai && !root_.empty()) {
    right -= ui::icon_button_width(Icon::Refresh, nullptr) + 4;
    ImGui::SetCursorScreenPos(ImVec2(right, o.y + std::round((head - ImGui::GetFrameHeight()) * 0.5f)));
    ImGui::BeginDisabled(ai_scanning_);
    if (ui::icon_button("ai_rescan", Icon::Refresh, tr("Look for AIs again"))) {
      reload_models();
      start_ai_scan();
    }
    ImGui::EndDisabled();
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y));
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("handle", ImVec2(std::max(1.0f, right - o.x - 4), head));
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
    const ImVec2 d = ImGui::GetIO().MouseDelta;
    ImGui::SetWindowPos(ImVec2(a.x + d.x, a.y + d.y));
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + head));
  ImGui::PushID(static_cast<int>(settings_page_));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px, 2));
  ImGui::BeginChild("page", ImVec2(b.x - o.x - 1, b.y - o.y - head - 1), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  const float seen = anim::ease_out(anim::since_change(ImGui::GetID("page_in"), static_cast<ImGuiID>(settings_page_) + 1, 0.2f));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * seen);
  bool changed = false;
  switch (settings_page_) {
    case SettingsPage::Look: changed |= appearance_page(settings_); break;
    case SettingsPage::Schema:
      changed |= schema_page(settings_);
      if (m != nullptr && m->snap && ui::icon_button("sizes", Icon::Undo, nullptr, false, tr("Reset block sizes in this view"))) save_view(*m, true);
      break;
    case SettingsPage::Keys: changed |= keys_page(settings_); break;
    case SettingsPage::Guide: guide_page(0); break;
    case SettingsPage::ProjectAbout: project_about_page(m); break;
    case SettingsPage::ProjectBuild: project_build_page(); break;
    default: settings_ai(m); break;
  }
  ImGui::Dummy(ImVec2(1, em));
  ImGui::PopStyleVar();
  ImGui::EndChild();
  ImGui::PopID();
  if (!api_edit_.empty()) draw_api_form();
  if (changed) settings_changed();
  ImGui::End();
}

// --- AI ----------------------------------------------------------------------------------------------------

void Ui::settings_ai(const Model* m) {
  if (root_.empty()) {
    ui::muted("%s", tr("Open a project to configure AI."));
    return;
  }
  if (!cfg_error_.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kRed), "%s", cfg_error_.c_str());
    ImGui::PopTextWrapPos();
    return;
  }
  if (!ai_scanned_once_ && !ai_scanning_) start_ai_scan();
  // One line: is it ready, else what is missing. The last thing done here is said in the same place.
  const bool ready = ai_health_.state == models::AiHealth::State::Ready;
  const bool said = !ai_msg_.empty();
  std::string line = ai_scanning_ ? std::string(tr("Searching...")) : said ? ai_msg_ : health_text(ai_health_, !launch_now_.empty());
  if (said && !ai_scanning_ && !ai_next_step_.empty()) line += "\n" + ai_next_step_;
  const ImU32 color = ai_scanning_ ? theme::kTextMuted : said ? (ai_failed_ ? theme::kRed : theme::kGreen) : ready ? theme::kGreen : theme::kOrange;
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(theme::col(color), "%s", with_icon(ai_scanning_ ? Icon::Search : ai_failed_ && said ? Icon::Error : said || ready ? Icon::CheckCircle : Icon::Warning, line).c_str());
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(1, ImGui::GetFontSize() * 0.5f));
  switch (settings_page_) {
    case SettingsPage::AiWho: settings_ai_levels(m); break;
    case SettingsPage::AiMcp: settings_ai_mcp(); break;
    default: settings_ai_connections(); break;
  }
}

void Ui::settings_ai_connections() {
  // The AIs of this project ([models.*]).
  const float fs = ImGui::GetFontSize();
  ui::group_begin(tr("In this project"));
  for (const auto& [name, t] : cfg_.models) {
    ImGui::PushID(name.c_str());
    const std::string model = models::tier_display_model(t);
    std::string note = t.is_mcp() ? (t.bound_client().empty() ? std::string(tr("any MCP client")) : models::mcp_client_name(t.bound_client())) : model;
    if (t.is_mcp() && !models::mcp_tier_model(t).empty()) note += ", " + models::mcp_tier_model(t);
    if (!t.is_mcp() && !t.base_url.empty()) note += ", " + host_of(t.base_url);
    // Ready or what it lacks, at the right.
    std::string state;
    ImU32 color = theme::kGreen;
    if (t.is_mcp()) {
      const auto* dc = t.bound_client().empty() ? nullptr : ai_res_.find_client(t.bound_client());  // karkas is registered there (no network)
      const bool lost = dc != nullptr && (!dc->connected || !dc->dead_command.empty());  // its entry starts nothing: ADR 0084
      state = lost ? tr("not connected") : tr("connected");
      if (lost) color = theme::kOrange;
    } else if (!t.key_env_error.empty()) {
      state = tr("bad key variable");
      color = theme::kRed;
    } else if (t.provider == "karkas_ai") {
      state = "Karkas Hub";
      color = theme::kTextMuted;
    } else if (t.provider == "openai_compat" && models::is_local_url(t.base_url)) {
      state = tr("no key needed");
    } else {
      const char* v = std::getenv(t.key_env().c_str());
      const bool set = v != nullptr && *v != '\0';
      state = set ? std::string(tr("ready")) : fmt::format(fmt::runtime(tr("{} is not set")), t.key_env());
      if (!set) color = theme::kOrange;
    }
    const float pencil = ui::icon_button_width(Icon::Pencil, nullptr);
    const float sw = std::min(ImGui::CalcTextSize(state.c_str()).x, ImGui::GetContentRegionAvail().x * 0.45f);
    ui::row({.name = name, .note = note, .control = sw + fs + pencil, .icon = t.is_mcp() ? Icon::Agent : Icon::Chip});
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x, at.y + (ImGui::GetFrameHeight() - fs) * 0.5f), ImGui::GetColorU32(theme::col(color)),
                                        ui::ellipsize(state, sw + 1).c_str());
    ImGui::SetCursorScreenPos(ImVec2(at.x + sw + fs, at.y));
    if (ui::icon_button("edit", Icon::Pencil, tr("Edit"))) start_api_edit(name);
    if (!t.key_env_error.empty()) ImGui::SetItemTooltip("%s", t.key_env_error.c_str());
    ImGui::PopID();
  }
  if (ui::row_button("api_add", Icon::Plus, tr("Another AI"))) start_api_edit("+");
  ui::group_end();

  // Keys, local servers and MCP clients of this computer, what is ready first.
  struct Found {
    std::string id, name, note;
    Icon icon = Icon::Chip;
    bool shown = false, used = false, ready = false;
    const models::DiscoveredApi* api = nullptr;
    const models::DiscoveredClient* client = nullptr;
  };
  std::vector<Found> found;
  for (const auto& a : ai_res_.apis) {
    const bool used = std::any_of(cfg_.models.begin(), cfg_.models.end(),
                                  [&](const auto& kv) { return kv.second.provider == a.provider && (a.provider == "anthropic" ? kv.second.base_url.empty() : host_of(kv.second.base_url) == host_of(a.base_url)); });
    found.push_back({"api_" + a.preset_id, a.name, api_note(a), Icon::Chip, a.ready || a.installed, used, a.ready, &a, nullptr});
  }
  for (const auto& c : ai_res_.clients) {
    const bool any = c.id == "generic";
    found.push_back({"mcp_" + c.id, any ? std::string(tr("Any MCP client")) : c.name, any ? std::string(".mcp.json") : c.found ? std::string(tr("MCP client")) : std::string(tr("not installed")), Icon::Agent,
                     c.found || c.connected || any, c.connected, c.found, nullptr, &c});
  }
  std::stable_sort(found.begin(), found.end(), [](const Found& x, const Found& y) { return x.ready && !y.ready; });
  const auto hidden = std::count_if(found.begin(), found.end(), [](const Found& f) { return !f.shown; });
  ui::group_begin(tr("On this computer"));
  for (const auto& f : found) {
    if (!f.shown && !ai_show_all_) continue;
    ImGui::PushID(f.id.c_str());
    // A connected AI has Disconnect in place of the state: its tiers leave the project with what named them (ADR 0076).
    const char* label = f.used ? tr("Disconnect") : tr("Connect");
    const Icon mark = f.used ? Icon::Close : Icon::Plus;
    ui::row({.name = f.name, .note = f.note, .control = ui::icon_button_width(mark, label), .icon = f.icon, .on = f.shown});
    if (ui::icon_button("connect", mark, nullptr, false, label)) {
      if (!f.used) {
        ImGui::OpenPopup("connect_menu");
      } else if (f.api != nullptr) {
        disconnect_discovered_api(*f.api);
      } else if (f.client != nullptr) {
        disconnect_discovered_mcp(f.client->id);
      }
    }
    if (f.used && ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", f.client != nullptr ? tr("Its karkas server and its AI leave the project; levels and roles it had go back to their defaults")
                                                  : tr("Its AIs leave the project; levels and roles they had go back to their defaults"));
    }
    ui::menu_under(true);
    if (ImGui::BeginPopup("connect_menu")) {
      const bool all = ImGui::MenuItem(with_icon(Icon::Home, tr("For the whole project")).c_str());
      const bool one = ImGui::MenuItem(with_icon(Icon::Layers, tr("As one more, for chosen blocks")).c_str());
      if (f.api != nullptr && all) connect_discovered_api(*f.api);
      if (f.api != nullptr && one) add_discovered_api(*f.api);
      if (f.client != nullptr && (all || one)) connect_discovered_mcp(f.client->id, all);
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  if (hidden > 0 || ai_show_all_) {
    const std::string more = ai_show_all_ ? std::string(tr("Only what is installed")) : fmt::format(fmt::runtime(tr("Show {} more")), hidden);
    if (ui::row_button("show_all", ai_show_all_ ? Icon::ChevronRight : Icon::ChevronDown, more.c_str())) ai_show_all_ = !ai_show_all_;
  }
  ui::group_end();
  settings_karkas_ai();
}

void Ui::settings_karkas_ai() {
  auto creds = models::load_credentials();
  const bool logged_in = creds && !creds->access_token.empty();
  const std::string hub = cfg_.hub_url.empty() && logged_in ? creds->hub : cfg_.hub_url;
  const auto* t = cfg_.tier("karkas");
  const bool on = t != nullptr && t->provider == "karkas_ai" && cfg_.roles.contains("orchestrator") && cfg_.roles.at("orchestrator") == "karkas";
  ui::group_begin("Karkas AI");
  if (hub.empty() && !on) {  // not open to everyone yet: the schema roles stay with the user's AI
    ui::row({.name = tr("The schema by Karkas AI"), .note = tr("not open yet"), .icon = Icon::Lock, .on = false});
    ui::group_end();
    return;
  }
  bool waiting = false;
  std::string note;
  {
    std::lock_guard lk(hub_login_->mu);
    waiting = hub_login_->waiting;
    note = waiting && !hub_login_->user_code.empty()
               ? fmt::format(fmt::runtime(tr("Open {} and enter the code {}")), hub_login_->verify_url, hub_login_->user_code)
               : hub_login_->message;
  }
  if (logged_in) {
    ui::row({.name = creds->user.empty() ? std::string(tr("Logged in")) : creds->user, .note = host_of(creds->hub),
             .control = ui::icon_button_width(Icon::User, tr("Log out")), .icon = Icon::User});
    if (ui::icon_button("logout", Icon::User, nullptr, false, tr("Log out"))) {
      (void)models::delete_credentials();
      std::lock_guard lk(hub_login_->mu);
      hub_login_->message = tr("Logged out.");
    }
  } else {
    ui::row({.name = tr("Log in"), .note = note.empty() ? host_of(hub) : note, .control = ui::icon_button_width(Icon::User, tr("Log in")), .icon = Icon::User,
             .note_color = waiting ? theme::kYellow : 0});
    ImGui::BeginDisabled(waiting);
    if (ui::icon_button("login", Icon::User, nullptr, false, tr("Log in"))) start_hub_login(hub);
    ImGui::EndDisabled();
  }
  // Schema roles on Karkas AI: [models.karkas] and the roles that decide the schema.
  bool want = on;
  ui::row({.name = tr("The schema by Karkas AI"), .note = tr("the code stays with your AI"), .control = ui::switch_width(), .icon = Icon::Schema});
  if (ui::switch_button("karkas_schema", &want)) {
    if (want) {
      (void)project::write_config_value(root_, "models.karkas", "provider", std::string("karkas_ai"));
      (void)project::write_config_value(root_, "models.karkas", "model", std::string("schema"));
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
  ui::group_end();
}

void Ui::start_hub_login(const std::string& hub) {
  auto st = hub_login_;
  auto alive = alive_;
  auto wake = wake_;
  {
    std::lock_guard lk(st->mu);
    st->waiting = true;
    st->message.clear();
    st->user_code.clear();
  }
  std::thread([st, alive, wake, hub]() {
    const auto http = models::web_transport();
    auto finish = [&](std::string msg) {
      std::lock_guard lk(st->mu);
      st->waiting = false;
      st->message = std::move(msg);
    };
    auto d = models::start_device_login(*http, hub, "karkas-gui");
    if (!d) return finish(d.error().message);
    {
      std::lock_guard lk(st->mu);
      st->user_code = d->user_code;
      st->verify_url = d->verify_url;
    }
    if (alive && alive->load() && wake) wake();
    const auto until = base::unix_now() + d->expires_s;
    while (base::unix_now() < until && alive && alive->load()) {
      std::this_thread::sleep_for(std::chrono::seconds(d->interval_s));
      auto r = models::poll_device_login(*http, hub, d->device_code);
      if (!r) return finish(r.error().message);
      if (!*r) continue;
      auto w = models::save_credentials(**r);
      finish(w ? std::string(tr("Logged in.")) : w.error().message);
      if (alive && alive->load() && wake) wake();
      return;
    }
    finish(tr("The code expired: log in again."));
  }).detach();
}

void Ui::settings_ai_levels(const Model* m) {
  const float combo_w = ImGui::GetFontSize() * 18;
  if (cfg_.models.empty()) {
    if (ui::empty_state(Icon::Chip, tr("No AI connected yet"), tr("Connections"))) settings_page_ = SettingsPage::AiConnect;
    return;
  }
  // What the agents would trip over with this choice (the health check of the tiers in use, ADR 0056).
  if (ai_scanned_once_ && ai_health_.issues.size() > 1) {
    ImGui::PushTextWrapPos(0);
    for (const auto& issue : ai_health_.issues) ImGui::TextColored(theme::col(theme::kOrange), "%s", with_icon(Icon::Warning, issue).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(1, ImGui::GetFontSize() * 0.5f));
  }
  auto combo = [&](const std::string& id, const std::string& cur, const char* none, float w, std::string* pick) {
    ImGui::SetNextItemWidth(w);
    return tier_combo(("##" + id).c_str(), cur, none, pick);
  };
  // Roles ([roles] or [mcp.roles]): what works where nothing closer is chosen.
  std::string pick;
  ui::group_begin(tr("By role"));
  for (const auto& r : kRoles) {
    auto it = cfg_.roles.find(r.id);
    const std::string cur = it == cfg_.roles.end() || it->second == "auto" ? "" : it->second;
    const float w = ui::row({.name = tr(r.name), .note = tr(r.does), .control = combo_w});
    const bool as_worker = std::string_view(r.id) == "repair" || std::string_view(r.id) == "builder";  // without its own it is the worker's (docs/adr/0085, 0092)
    if (combo(std::string("role_") + r.id, cur, as_worker ? tr("as the worker") : tr("by size of the task"), w, &pick)) set_pin("roles", r.id, pick.empty() ? "auto" : pick);
  }
  ui::group_end();

  // Levels ([levels] or [mcp.levels]).
  int max_level = 1;
  std::map<int, std::vector<std::string>> at_level;
  if (m != nullptr && m->snap) {
    for (const auto& b : m->snap->blocks) {
      const int lv = project::block_level(b.id);
      max_level = std::max(max_level, lv);
      at_level[lv].push_back(std::string(project::last_segment(b.id)));
    }
  }
  for (const auto& [lv, t] : cfg_.levels) max_level = std::max(max_level, lv);
  max_level = std::min(16, max_level + ai_extra_levels_);
  ui::group_begin(tr("By level, before the role"));
  for (int lv = 0; lv <= max_level; ++lv) {
    std::string what = lv == 0 ? std::string(tr("the whole project")) : std::string();
    if (lv > 0) {
      auto& names = at_level[lv];
      std::sort(names.begin(), names.end());
      names.erase(std::unique(names.begin(), names.end()), names.end());
      what = base::join(names, ", ");
    }
    auto it = cfg_.levels.find(lv);
    const float w = ui::row({.name = fmt::format(fmt::runtime(tr("Level {}")), lv), .note = what, .control = combo_w});
    if (combo("lv" + std::to_string(lv), it == cfg_.levels.end() ? "" : it->second, tr("by role"), w, &pick)) set_pin("levels", std::to_string(lv), pick);
  }
  if (max_level < 16 && ui::row_button("add_lvl", Icon::Plus, tr("One level deeper"))) ++ai_extra_levels_;
  ui::group_end();

  // Blocks ([blocks] or [mcp.blocks]).
  ui::group_begin(tr("By block with everything inside it, before all"));
  const float cross = ui::icon_button_width(Icon::Close, nullptr);
  const auto pins = cfg_.block_tiers;  // set_pin reloads cfg_
  for (const auto& [b, t] : pins) {
    ImGui::PushID(b.c_str());
    const bool known = m == nullptr || !m->snap || m->snap->block(b) != nullptr;
    const float w = ui::row({.name = b, .note = known ? std::string() : std::string(tr("no such block")), .control = combo_w + cross + 4, .icon = Icon::Cube, .note_color = theme::kOrange});
    if (combo("bk", t, tr("by level"), w - cross - 4, &pick)) set_pin("blocks", b, pick);
    ImGui::SameLine(0, 4);
    if (ui::icon_button("bk_x", Icon::Close, tr("Remove"))) set_pin("blocks", b, "");
    ImGui::PopID();
  }
  if (m != nullptr && m->snap && !m->snap->blocks.empty()) {
    if (ui::row_button("pin_block", Icon::Plus, tr("Choose a block"))) ImGui::OpenPopup("pin_block_menu");
    ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 18, 0), ImVec2(ImGui::GetFontSize() * 30, ImGui::GetFontSize() * 24));
    if (ImGui::BeginPopup("pin_block_menu")) {
      for (const auto& b : m->snap->blocks) {
        if (!cfg_.block_tiers.contains(b.id) && ImGui::MenuItem(b.id.c_str())) set_pin("blocks", b.id, cfg_.models.begin()->first);
      }
      ImGui::EndPopup();
    }
  }
  ui::group_end();
}

void Ui::settings_ai_mcp() {
  const std::array<const char*, 2> who = {tr("The chosen AIs"), tr("MCP client")};
  int at = cfg_.mcp() ? 1 : 0;
  ui::group_begin("");
  ui::row({.name = tr("Who answers the agents"), .control = ui::segmented_width(who)});
  if (ui::segmented("mode", who, &at)) set_mode(at == 1 ? "mcp" : "api");
  const std::array<const char*, 2> client = {tr("Any"), "Claude Code"};
  at = cfg_.mcp_claude_only() ? 1 : 0;
  ui::row({.name = tr("MCP client"), .control = ui::segmented_width(client)});
  if (ui::segmented("client", client, &at)) set_mcp_client(at == 1 ? "claude" : "any");
  if (cfg_.mcp_claude_only()) {
    ui::row({.name = tr("Claude of the same strength as the chosen AIs"), .control = ui::icon_button_width(Icon::Sliders, tr("Set"))});
    if (ui::icon_button("fit_mcp", Icon::Sliders, nullptr, false, tr("Set"))) fit_mcp_models();
  }
  // On: who starts (the clients of the project, or the one karkas.toml names); none here is said too (ADR 0076).
  bool launch_on = !cfg_.mcp_launch.empty();
  std::string launch_note;
  if (cfg_.mcp_launch == "custom") {
    launch_note = tr("Own command");
  } else if (launch_on && cfg_.mcp_launch != "auto") {
    launch_note = models::mcp_client_name(cfg_.mcp_launch);
  } else if (launch_on) {
    std::vector<std::string> names;
    for (const auto& id : launch_clients_) names.push_back(models::mcp_client_name(id));
    launch_note = names.empty() ? std::string(tr("no client of this project can start here")) : base::join(names, ", ");
  }
  ui::row({.name = tr("Start the client by itself"), .note = launch_note, .control = ui::switch_width()});
  if (ui::switch_button("mcp_launch", &launch_on)) set_mcp_launch(launch_on);
  ui::group_end();

  ui::group_begin(tr("For a client set up by hand"));
  const std::string snip = models::generic_mcp_snippet(root_);
  ui::row({.name = ".mcp.json", .control = ImGui::GetFrameHeight(), .icon = Icon::File});
  ui::copy_button("ai_copy_snip", snip);
  const float w = ui::row_free_begin();
  ImGui::PushFont(theme::mono_font());
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kTextMuted));
  ImGui::TextUnformatted(snip.c_str());
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  ImGui::PopFont();
  ui::row_free_end();
  ui::group_end();
}

// --- one AI: a dialog ----------------------------------------------------------------------------------------

void Ui::draw_api_form() {
  const float em = ImGui::GetFontSize();
  const bool is_new = api_edit_ == "+";
  const char* popup = "###api_form";
  if (!ImGui::IsPopupOpen(popup)) ImGui::OpenPopup(popup);
  const ImVec2 c(ImGui::GetWindowPos().x + ImGui::GetWindowWidth() * 0.5f, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() * 0.45f);
  ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(std::min(em * 38, ImGui::GetMainViewport()->WorkSize.x * 0.92f), 0));
  // Its height follows its fields, up to the window's: then it scrolls (on a small window its buttons were cut off).
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, ImGui::GetMainViewport()->WorkSize.y * kDialogShare));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(em * 1.6f), std::round(em * 1.4f)));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::col(theme::kSideBg));
  const bool shown = ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  if (!shown) return;
  const auto& presets = models::provider_presets();
  ImGui::PushFont(theme::title_font());
  ImGui::TextUnformatted(is_new ? tr("Another AI") : api_edit_.c_str());
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(1, em * 0.4f));
  if (const auto* t = is_new ? nullptr : cfg_.tier(api_edit_); t != nullptr && !t->key_env_error.empty()) {
    // The file's api_key_env was not taken (ADR 0057): Save writes the variable's name over it.
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kRed), "%s", tr("The file holds a key instead of the name of its variable. Enter the name and revoke that key."));
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(1, em * 0.4f));
  }
  auto field = [&](const char* name) {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + em * 0.4f);
    ui::muted("%s", name);
    ImGui::SetNextItemWidth(-1);
  };
  auto said = [&](const std::string& text, ImU32 color) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(color), "%s", text.c_str());
    ImGui::PopTextWrapPos();
  };

  // One list: the services with known addresses, any other API, an MCP client.
  field(tr("Service"));
  const std::string service = api_provider_ == 2      ? std::string(tr("MCP client"))
                              : api_preset_idx_ != 0 ? presets[static_cast<std::size_t>(api_preset_idx_ - 1)].name
                              : api_provider_ == 1   ? std::string(tr("Another API like OpenAI's"))
                                                     : std::string(tr("Another API like Anthropic's"));
  if (ImGui::BeginCombo("##api_service", service.c_str(), ImGuiComboFlags_HeightLarge)) {
    for (std::size_t i = 0; i < presets.size(); ++i) {
      const int idx = static_cast<int>(i + 1);
      if (!ImGui::Selectable(presets[i].name.c_str(), api_provider_ != 2 && api_preset_idx_ == idx)) continue;
      api_preset_idx_ = idx;
      api_provider_ = presets[i].provider == "openai_compat" ? 1 : 0;
      copy_text(api_url_, presets[i].base_url);
      copy_text(api_env_, presets[i].api_key_env);
      const auto* disc = ai_res_.find_api(presets[i].id);
      copy_text(api_model_, disc != nullptr && !disc->default_strong.empty() ? disc->default_strong : presets[i].strong.model);
      api_live_models_ = disc != nullptr && disc->ready && !disc->models.empty() ? disc->models : std::vector<std::string>{};
      api_fetch_msg_.clear();
      if (is_new) copy_text(api_name_, presets[i].id);
    }
    ImGui::Separator();
    for (int p : {1, 0}) {
      if (ImGui::Selectable(p == 1 ? tr("Another API like OpenAI's") : tr("Another API like Anthropic's"), api_provider_ == p && api_preset_idx_ == 0)) {
        if (api_provider_ == 2) api_model_[0] = '\0';
        api_provider_ = p;
        api_preset_idx_ = 0;
      }
    }
    ImGui::Separator();
    if (ImGui::Selectable(tr("MCP client"), api_provider_ == 2)) {
      if (api_provider_ != 2) api_model_[0] = '\0';  // an API model is no model of an MCP client
      api_provider_ = 2;
      if (api_mcp_client_[0] == '\0') copy_text(api_mcp_client_, "generic");
      if (is_new) copy_text(api_name_, std::string("mcp_") + api_mcp_client_);
    }
    ImGui::EndCombo();
  }

  if (api_provider_ == 2) {
    field(tr("Client"));
    const std::string cur = api_mcp_client_[0] != '\0' ? std::string(api_mcp_client_) : std::string("generic");
    if (ImGui::BeginCombo("##api_mcp_client", cur == "generic" ? tr("Any MCP client") : models::mcp_client_name(cur).c_str())) {
      for (const auto& k : models::mcp_client_kinds()) {
        const auto* dc = ai_res_.find_client(k.id);
        std::string label = k.id == "generic" ? std::string(tr("Any MCP client")) : k.name;
        if (dc != nullptr && dc->connected && dc->dead_command.empty()) label += std::string(", ") + tr("connected");
        if (!ImGui::Selectable(label.c_str(), k.id == cur)) continue;
        copy_text(api_mcp_client_, k.id);
        if (is_new && (api_name_[0] == '\0' || std::string_view(api_name_).starts_with("mcp_"))) copy_text(api_name_, "mcp_" + k.id);
      }
      ImGui::EndCombo();
    }
  }
  if (is_new) {
    field(tr("Name"));
    ImGui::InputTextWithHint("##api_name", api_provider_ == 2 ? "mcp_cursor" : "strong, cheap, local", api_name_, sizeof api_name_);
  }
  if (api_provider_ != 2 && api_preset_idx_ == 0) {
    field(tr("Address"));
    ImGui::InputTextWithHint("##api_url", api_provider_ == 1 ? "http://127.0.0.1:11434/v1" : "https://api.anthropic.com", api_url_, sizeof api_url_);
  }

  std::vector<std::string> suggestions = api_live_models_;
  if (api_provider_ != 2 && suggestions.empty()) {
    if (api_preset_idx_ > 0) {
      const auto& p = presets[static_cast<std::size_t>(api_preset_idx_ - 1)];
      const auto* disc = ai_res_.find_api(p.id);
      suggestions = disc != nullptr && !disc->models.empty() ? disc->models : p.suggested_models;
    } else if (api_provider_ == 0) {
      if (const auto* a = models::find_provider_preset("anthropic")) suggestions = a->suggested_models;
    }
  }
  field(api_provider_ == 2 ? tr("Model (optional)") : tr("Model"));
  const bool can_ask = api_provider_ == 1;
  const float arrow = suggestions.empty() ? 0.0f : ImGui::GetFrameHeight() + 4;
  const float ask = can_ask ? ui::icon_button_width(Icon::Refresh, nullptr) + 4 : 0.0f;
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - arrow - ask);
  ImGui::InputTextWithHint("##api_model", api_provider_ == 2 ? tr("the client's own") : suggestions.empty() ? "qwen3-coder" : suggestions.front().c_str(), api_model_, sizeof api_model_);
  if (!suggestions.empty()) {
    ImGui::SameLine(0, 4);
    if (ImGui::BeginCombo("##api_models", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
      for (const auto& mdl : suggestions) {
        if (ImGui::Selectable(mdl.c_str(), mdl == api_model_)) copy_text(api_model_, mdl);
      }
      ImGui::EndCombo();
    }
  }
  if (can_ask) {
    ImGui::SameLine(0, 4);
    ImGui::BeginDisabled(api_fetching_ || api_url_[0] == '\0');
    if (ui::icon_button("fetch", Icon::Refresh, tr("Ask the server for its models"))) fetch_form_models();
    ImGui::EndDisabled();
  }
  if (!api_fetch_msg_.empty()) said(api_fetch_msg_, theme::kTextMuted);

  // The NAME of the variable that holds the key, never the key itself (ADR 0011, 0057): a pasted key is masked
  // at once, refused, and never written or shown.
  const std::string env_in(base::trim(api_env_));
  if (api_provider_ != 2 && !(api_provider_ == 1 && models::is_local_url(api_url_))) {
    const bool secret = project::looks_like_secret(env_in);
    const std::string def = api_provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY";
    field(tr("Variable with the key"));
    ImGui::InputTextWithHint("##api_env", def.c_str(), api_env_, sizeof api_env_, secret ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None);
    if (!env_in.empty() && !project::is_env_var_name(env_in)) {
      said(secret ? tr("This is the key itself. Enter the name of its variable, for example DEEPSEEK_API_KEY.") : tr("A-Z, digits and _, for example MY_API_KEY"), theme::kRed);
    } else {
      const std::string env = env_in.empty() ? def : env_in;
      const char* v = std::getenv(env.c_str());
      const bool set = v != nullptr && *v != '\0';
      said(with_icon(set ? Icon::Check : Icon::Warning, fmt::format(fmt::runtime(set ? tr("{} is set") : tr("{} is not set")), env)), set ? theme::kGreen : theme::kOrange);
    }
  }

  const std::string name = api_name_;
  const bool name_ok = valid_tier_name(name) && (!is_new || cfg_.tier(name) == nullptr);
  if (!name.empty() && !name_ok) said(tr("name: a-z, 0-9, _ or -, not taken"), theme::kRed);
  const bool key_ok = api_provider_ == 2 || env_in.empty() || project::is_env_var_name(env_in);  // ADR 0057
  const bool ok = name_ok && key_ok && (api_provider_ == 2 || api_model_[0] != '\0');         // an MCP tier needs no model (ADR 0056)
  // Levels, blocks and roles that use it: such an AI cannot be deleted.
  std::vector<std::string> users;
  if (!is_new) {
    for (const auto& [lv, t] : cfg_.levels) {
      if (t == api_edit_) users.push_back(fmt::format(fmt::runtime(tr("level {}")), lv));
    }
    for (const auto& [blk, t] : cfg_.block_tiers) {
      if (t == api_edit_) users.push_back(blk);
    }
    for (const auto& [r, t] : cfg_.roles) {
      if (t == api_edit_) users.push_back(tr_role(r));
    }
  }
  ImGui::Dummy(ImVec2(1, em * 0.8f));
  ImGui::BeginDisabled(!ok);
  const bool save = ui::primary_button(is_new ? tr("Connect") : tr("Save"));
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool cancel = ImGui::Button(tr("Cancel")) || (ImGui::IsKeyPressed(ImGuiKey_Escape) && ImGui::IsWindowFocused());
  bool erase = false;
  if (!is_new) {
    const float w = ui::icon_button_width(Icon::Trash, tr("Delete"));
    ImGui::SameLine(ImGui::GetContentRegionMax().x - w);
    ImGui::BeginDisabled(!users.empty());
    erase = ui::icon_button("api_del", Icon::Trash, nullptr, false, tr("Delete"));
    ImGui::EndDisabled();
    if (!users.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("%s", fmt::format(fmt::runtime(tr("used by: {}")), base::join(users, ", ")).c_str());
    }
  }
  bool done = cancel;
  if (save) {
    const std::string sec = "models." + name;
    auto put = [&](const char* key, const std::string& val) -> bool {
      auto r = project::write_config_value(root_, sec, key, val.empty() ? std::nullopt : std::optional<std::string>(val));
      if (!r) ai_result(r);
      return static_cast<bool>(r);
    };
    const bool mcp = api_provider_ == 2;
    const bool saved = put("provider", kProviders[api_provider_]) && put("model", api_model_) && put("client", mcp ? api_mcp_client_ : "") &&
                       put("base_url", mcp ? "" : api_url_) && put("api_key_env", mcp ? std::string() : env_in);
    if (saved) ai_say(fmt::format(fmt::runtime(tr("Saved: {}")), name));
    done = true;
  }
  if (erase) {
    auto r = project::erase_config_section(root_, "models." + api_edit_);
    reload_models();
    if (!r) {
      ai_result(std::unexpected(r.error()));
    } else {
      ai_say(cfg_.tier(api_edit_) != nullptr ? std::string(tr("it is also in ~/.config/karkas/config.toml")) : fmt::format(fmt::runtime(tr("Deleted: {}")), api_edit_));
    }
    done = true;
  }
  if (done) {
    api_edit_.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  if (save || erase) {
    reload_models();
    sync_claude_agents(root_, cfg_);
    w_.reload_config();
    start_ai_scan();
  }
}

}  // namespace kk::gui
