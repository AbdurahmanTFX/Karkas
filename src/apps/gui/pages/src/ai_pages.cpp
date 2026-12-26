#include "kk/gui/ai_pages.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/dialog_fit.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/settings_ui.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tier_combo.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/http.hpp"
#include "kk/models/hub.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

namespace {

void copy_to(char* buf, std::size_t size, const std::string& s) {
  std::snprintf(buf, size, "%s", s.c_str());
}

const char* const kProviders[] = {"anthropic", "openai_compat", "mcp"};

struct RoleText {
  const char* id;
  const char* name;
  const char* does;
  const char* own = "";  // the tier it has when none is chosen; "" = it depends on the task
};

constexpr RoleText kRoles[] = {
    {"assistant", "Assistant", "answers you in the chat and hands the work to the agents"},
    {"orchestrator", "Orchestrator", "decides which block a task goes to"},
    {"architect", "Architect", "designs the schema"},
    {"navigator", "Navigator", "finds the block inside a group"},
    {"worker", "Worker", "writes the code of a block"},
    {"tester", "Tester", "writes the tests of a block"},
    {"designer", "Designer", "looks at screenshots of the result"},
    {"composer", "Composer", "wires the blocks into the program"},
    {"repair", "Repair", "makes the whole project build again"},
    {"builder", "Builder", "writes a small project as a whole"},
    {"ask", "Answers", "answers questions about a block"},
    {"marker", "Formulas", "writes what the parts of a block guarantee", "cheap"},
    {"critic", "Critic", "looks for mistakes in a new formula", "cheap"},
    {"translator", "Translator", "says a request in the words of the project", "cheap"},
    {"localizer", "Localizer", "reads the code of the places found and names the cause of a bug", "medium"},
    {"linker", "Linker", "says which guarantee each test checks", "cheap"},
    {"librarian", "Librarian", "looks through the library for the block you describe", "cheap"},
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

void AiPages::poll() {
  if (api_fetch_) {
    std::lock_guard lk(api_fetch_->mu);
    if (api_fetch_->done) {
      api_fetching_ = false;
      if (!api_fetch_->error.empty()) {
        fetch_msg_ = api_fetch_->error;
      } else if (api_fetch_->models.empty()) {
        fetch_msg_ = tr("Server responded, but returned no models.");
      } else {
        live_models_ = api_fetch_->models;
        fetch_msg_ = fmt::format(fmt::runtime(provider_ == 2 ? tr("The client has {} models") : tr("Loaded {} models from server")), live_models_.size());
        if (model_[0] == '\0' && provider_ != 2) copy_to(model_, sizeof model_, live_models_.front());
      }
      api_fetch_.reset();
    }
  }
}

void AiPages::fetch_models() {
  if (provider_ == 2) {
    ask([client = std::string(mcp_client_)] { return models::client_models(client); });
    return;
  }
  std::string url = url_;
  if (url.empty()) {
    fetch_msg_ = tr("Enter a server address first.");
    return;
  }
  const std::string typed(base::trim(env_));
  if (!typed.empty() && !project::is_env_var_name(typed)) {
    fetch_msg_ = tr("Enter the name of the variable, not the key");
    return;
  }
  std::string env = !typed.empty() ? typed : std::string(provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY");
  if (models::is_local_url(url)) env.clear();
  ask([url, env] {
    const auto http = models::web_transport();
    return models::fetch_models(url, env, *http, 2000);
  });
}

void AiPages::ask(std::function<Result<std::vector<std::string>>()> models_of) {
  auto st = std::make_shared<ModelFetch>();
  api_fetch_ = st;
  api_fetching_ = true;
  fetch_msg_ = provider_ == 2 ? tr("Asking the client...") : tr("Querying server...");
  auto alive = s_.alive;
  auto wake = s_.wake;
  std::thread([st, alive, wake, models_of = std::move(models_of)]() {
    auto r = models_of();
    {
      std::lock_guard lk(st->mu);
      if (r) st->models = std::move(*r);
      else st->error = r.error().message;
      st->done = true;
    }
    if (alive && alive->load() && wake) wake();
  }).detach();
}

// --- one AI: what its dialog (ui_settings.cpp) starts with ----------------------------------------

void AiPages::start_edit(const std::string& tier) {
  api_edit_ = tier;
  live_models_.clear();
  fetch_msg_.clear();
  api_fetching_ = false;
  api_fetch_.reset();
  const project::ModelTier* t = tier == "+" ? nullptr : ai_.cfg().tier(tier);
  copy_to(name_, sizeof name_, tier == "+" ? "" : tier);
  copy_to(model_, sizeof model_, t ? models::mcp_tier_model(*t) : "");
  copy_to(url_, sizeof url_, t ? t->base_url : "");
  copy_to(env_, sizeof env_, t ? t->api_key_env : "");
  copy_to(mcp_client_, sizeof mcp_client_, t ? t->mcp_client : "");
  effort_ = t ? t->effort : "";
  if (t == nullptr) {
    provider_ = 1;  // default new entry: OpenAI-compatible API
  } else if (t->is_mcp()) {
    provider_ = 2;
  } else {
    provider_ = t->provider == "openai_compat" ? 1 : 0;
  }
  preset_idx_ = 0;
  if (t != nullptr && !t->is_mcp()) {
    const auto& presets = models::provider_presets();
    for (std::size_t i = 0; i < presets.size(); ++i) {
      if (presets[i].provider == t->provider && presets[i].base_url == t->base_url) {
        preset_idx_ = static_cast<int>(i + 1);
        // The file's value was not taken (a key pasted there, ADR 0057): offer the preset's variable, Save fixes the file.
        if (!t->key_env_error.empty()) copy_to(env_, sizeof env_, presets[i].api_key_env);
        break;
      }
    }
  }
}

// --- AI ----------------------------------------------------------------------------------------------------

void AiPages::draw(const Model* m) {
  if (s_.root.empty()) {
    ui::muted("%s", tr("Open a project to configure AI."));
    return;
  }
  if (!ai_.cfg_error().empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kRed), "%s", ai_.cfg_error().c_str());
    ImGui::PopTextWrapPos();
    return;
  }
  if (!ai_.scanned() && !ai_.scanning()) ai_.start_scan();
  // One line: is it ready, else what is missing. The last thing done here is said in the same place.
  const bool ready = ai_.health().state == models::AiHealth::State::Ready;
  const bool said = !ai_.said().text.empty();
  std::string line = ai_.scanning() ? std::string(tr("Searching...")) : said ? ai_.said().text : health_text(ai_.health(), !ai_.launch_now().empty());
  if (said && !ai_.scanning() && !ai_.said().next.empty()) line += "\n" + ai_.said().next;
  const ImU32 color = ai_.scanning() ? theme::kTextMuted : said ? (ai_.said().failed ? theme::kRed : theme::kGreen) : ready ? theme::kGreen : theme::kOrange;
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(theme::col(color), "%s", with_icon(ai_.scanning() ? Icon::Search : ai_.said().failed && said ? Icon::Error : said || ready ? Icon::CheckCircle : Icon::Warning, line).c_str());
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(1, ImGui::GetFontSize() * 0.5f));
  switch (s_.shown.page) {
    case SettingsPage::AiWho: levels(m); break;
    case SettingsPage::AiMcp: clients(); break;
    default: connections(); break;
  }
}

void AiPages::connections() {
  // The AIs of this project ([models.*]).
  const float fs = ImGui::GetFontSize();
  ui::group_begin(tr("In this project"));
  for (const auto& [name, t] : ai_.cfg().models) {
    if (!t.of.empty()) continue;  // one of these with another model, for a place
    ImGui::PushID(name.c_str());
    const std::string model = models::tier_display_model(t);
    std::string note = t.is_mcp() ? (t.bound_client().empty() ? std::string(tr("any MCP client")) : models::mcp_client_name(t.bound_client())) : model;
    if (t.is_mcp() && !models::mcp_tier_model(t).empty()) note += ", " + models::mcp_tier_model(t);
    if (!t.is_mcp() && !t.base_url.empty()) note += ", " + host_of(t.base_url);
    // Ready or what it lacks, at the right.
    std::string state;
    ImU32 color = theme::kGreen;
    if (t.is_mcp()) {
      const auto* dc = t.bound_client().empty() ? nullptr : ai_.found().find_client(t.bound_client());  // karkas is registered there (no network)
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
    if (ui::icon_button("edit", Icon::Pencil, tr("Edit"))) start_edit(name);
    if (!t.key_env_error.empty()) ImGui::SetItemTooltip("%s", t.key_env_error.c_str());
    ImGui::PopID();
  }
  if (ui::row_button("api_add", Icon::Plus, tr("Another AI"))) start_edit("+");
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
  for (const auto& a : ai_.found().apis) {
    const bool used = std::any_of(ai_.cfg().models.begin(), ai_.cfg().models.end(),
                                  [&](const auto& kv) { return kv.second.provider == a.provider && (a.provider == "anthropic" ? kv.second.base_url.empty() : host_of(kv.second.base_url) == host_of(a.base_url)); });
    found.push_back({"api_" + a.preset_id, a.name, api_note(a), Icon::Chip, a.ready || a.installed, used, a.ready, &a, nullptr});
  }
  for (const auto& c : ai_.found().clients) {
    const bool any = c.id == "generic";
    found.push_back({"mcp_" + c.id, any ? std::string(tr("Any MCP client")) : c.name, any ? std::string(".mcp.json") : c.found ? std::string(tr("MCP client")) : std::string(tr("not installed")), Icon::Agent,
                     c.found || c.connected || any, c.connected, c.found, nullptr, &c});
  }
  std::stable_sort(found.begin(), found.end(), [](const Found& x, const Found& y) { return x.ready && !y.ready; });
  const auto hidden = std::count_if(found.begin(), found.end(), [](const Found& f) { return !f.shown; });
  ui::group_begin(tr("On this computer"));
  for (const auto& f : found) {
    if (!f.shown && !show_all_) continue;
    ImGui::PushID(f.id.c_str());
    // A connected AI has Disconnect in place of the state: its tiers leave the project with what named them (ADR 0076).
    const char* label = f.used ? tr("Disconnect") : tr("Connect");
    const Icon mark = f.used ? Icon::Close : Icon::Plus;
    ui::row({.name = f.name, .note = f.note, .control = ui::icon_button_width(mark, label), .icon = f.icon, .on = f.shown});
    if (ui::icon_button("connect", mark, nullptr, false, label)) {
      if (!f.used) {
        ImGui::OpenPopup("connect_menu");
      } else if (f.api != nullptr) {
        ai_.disconnect_api(*f.api);
      } else if (f.client != nullptr) {
        ai_.disconnect_client(f.client->id);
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
      if (f.api != nullptr && all) ai_.connect_api(*f.api);
      if (f.api != nullptr && one) ai_.add_api(*f.api);
      if (f.client != nullptr && (all || one)) ai_.connect_client(f.client->id, all);
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  if (hidden > 0 || show_all_) {
    const std::string more = show_all_ ? std::string(tr("Only what is installed")) : fmt::format(fmt::runtime(tr("Show {} more")), hidden);
    if (ui::row_button("show_all", show_all_ ? Icon::ChevronRight : Icon::ChevronDown, more.c_str())) show_all_ = !show_all_;
  }
  ui::group_end();
  karkas_ai();
}

void AiPages::karkas_ai() {
  auto creds = models::load_credentials();
  const bool logged_in = creds && !creds->access_token.empty();
  const std::string hub = ai_.cfg().hub_url.empty() && logged_in ? creds->hub : ai_.cfg().hub_url;
  const auto* t = ai_.cfg().tier("karkas");
  const bool on = t != nullptr && t->provider == "karkas_ai" && ai_.cfg().roles.contains("orchestrator") && ai_.cfg().roles.at("orchestrator") == "karkas";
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
      (void)project::write_config_value(s_.root, "models.karkas", "provider", std::string("karkas_ai"));
      (void)project::write_config_value(s_.root, "models.karkas", "model", std::string("schema"));
      for (const char* role : {"architect", "orchestrator", "navigator", "adapt"}) ai_.set_pin("roles", role, "karkas");
    } else {
      ai_.set_pin("roles", "architect", "strong");
      ai_.set_pin("roles", "orchestrator", "strong");
      ai_.set_pin("roles", "navigator", "medium");
      ai_.set_pin("roles", "adapt", "auto");
    }
    ai_.reload();
    s_.worker.reload_config();
    ai_.start_scan();
  }
  ui::group_end();
}

void AiPages::start_hub_login(const std::string& hub) {
  auto st = hub_login_;
  auto alive = s_.alive;
  auto wake = s_.wake;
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

void AiPages::levels(const Model* m) {
  const float combo_w = ImGui::GetFontSize() * 25;
  if (ai_.cfg().models.empty()) {
    if (ui::empty_state(Icon::Chip, tr("No AI connected yet"), tr("Connections"))) s_.shown.page = SettingsPage::AiConnect;
    return;
  }
  // What the agents would trip over with this choice (the health check of the tiers in use, ADR 0056).
  if (ai_.scanned() && ai_.health().issues.size() > 1) {
    ImGui::PushTextWrapPos(0);
    for (const auto& issue : ai_.health().issues) ImGui::TextColored(theme::col(theme::kOrange), "%s", with_icon(Icon::Warning, issue).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(1, ImGui::GetFontSize() * 0.5f));
  }
  // The title of a group; over its first row the names of the two columns (docs/adr/0119).
  std::optional<ImVec2> title_at;
  const auto titled = [&](const char* title) {
    title_at = ImGui::GetCursorScreenPos();
    ui::group_begin(title);
  };
  // An AI, and beside it how much it thinks (docs/adr/0109): of `map` "" (a role), "levels" or "blocks".
  auto combo = [&](const std::string& id, const std::string& cur, const char* none, float w, std::string* pick, const std::string& map, const std::string& key,
                   const std::string& effort, const char* no_effort) {
    const float ew = std::round(w * 0.36f);
    const float x = ImGui::GetCursorScreenPos().x;
    if (const auto at = std::exchange(title_at, std::nullopt); at && x > at->x + ImGui::GetFontSize() * 10) {  // not under the name, as in a narrow window
      const ImU32 quiet = ImGui::GetColorU32(theme::col(theme::kTextMuted));
      ImGui::GetWindowDrawList()->AddText(ImVec2(x, at->y), quiet, tr("Model"));
      ImGui::GetWindowDrawList()->AddText(ImVec2(x + w - ew, at->y), quiet, tr("Thinks"));
    }
    ImGui::SetNextItemWidth(w - ew - 4);
    const bool chosen = tier_combo(ai_, ("##" + id).c_str(), cur, none, pick);
    ImGui::SameLine(0, 4);
    ImGui::SetNextItemWidth(ew);
    const auto known = ai_.efforts(cur);
    std::string level;
    ImGui::BeginDisabled(known.empty() && effort.empty());
    const bool thinks = effort_combo(("##effort_" + id).c_str(), effort, no_effort, known, &level);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("%s", known.empty() ? tr("This client has no setting for how much its model thinks") : tr("How long the model thinks before it answers. More: a hard task comes out better, but it takes longer and costs more."));
    }
    if (thinks) ai_.set_effort(map, key, level);
    return chosen;
  };
  const auto said = [](const auto& map, const auto& key) {
    const auto it = map.find(key);
    return it == map.end() ? std::string() : it->second;
  };
  // Roles ([roles] or [mcp.roles]): what works where nothing closer is chosen.
  std::string pick;
  auto unset = ai_.cfg();  // the assistant goes by the other choices until it has its own (docs/adr/0098)
  unset.roles.erase("assistant");
  const std::string chat_tier = unset.assistant_tier();
  titled(tr("By role"));
  for (const auto& r : kRoles) {
    auto it = ai_.cfg().roles.find(r.id);
    const std::string cur = it == ai_.cfg().roles.end() || it->second == "auto" ? "" : it->second;
    const float w = ui::row({.name = tr(r.name), .note = tr(r.does), .control = combo_w});
    const bool as_worker = std::string_view(r.id) == "repair" || std::string_view(r.id) == "builder";  // without its own it is the worker's (docs/adr/0085, 0092)
    const std::string by_default = std::string_view(r.id) == "assistant" ? chat_tier : std::string(r.own);
    const std::string own = fmt::format(fmt::runtime(tr("{} by default")), ai_.cfg().tier(by_default) == nullptr ? by_default : ai_.tier_label(by_default));
    const auto* works = ai_.cfg().tier(cur);  // what "as usual" is here, when the AI has a level of its own
    const std::string usual = works == nullptr || works->effort.empty() ? std::string(tr("as usual")) : fmt::format(fmt::runtime(tr("as usual: {}")), effort_name(works->effort));
    if (combo(std::string("role_") + r.id, cur, *r.own != '\0' || std::string_view(r.id) == "assistant" ? own.c_str() : as_worker ? tr("as the worker") : tr("auto, by size of the task"), w, &pick, "", r.id,
              said(ai_.cfg().role_effort, std::string(r.id)), usual.c_str()))
      ai_.set_pin("roles", r.id, pick.empty() ? "auto" : pick);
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
  for (const auto& [lv, t] : ai_.cfg().levels) max_level = std::max(max_level, lv);
  max_level = std::min(16, max_level + extra_levels_);
  titled(tr("By level, before the role"));
  for (int lv = 0; lv <= max_level; ++lv) {
    std::string what = lv == 0 ? std::string(tr("the whole project")) : std::string();
    if (lv > 0) {
      auto& names = at_level[lv];
      std::sort(names.begin(), names.end());
      names.erase(std::unique(names.begin(), names.end()), names.end());
      what = base::join(names, ", ");
    }
    auto it = ai_.cfg().levels.find(lv);
    const float w = ui::row({.name = fmt::format(fmt::runtime(tr("Level {}")), lv), .note = what, .control = combo_w});
    if (combo("lv" + std::to_string(lv), it == ai_.cfg().levels.end() ? "" : it->second, tr("by role"), w, &pick, "levels", std::to_string(lv), said(ai_.cfg().level_effort, lv), tr("by role")))
      ai_.set_pin("levels", std::to_string(lv), pick);
  }
  if (max_level < 16 && ui::row_button("add_lvl", Icon::Plus, tr("One level deeper"))) ++extra_levels_;
  ui::group_end();

  // Blocks ([blocks] or [mcp.blocks]).
  titled(tr("By block with everything inside it, before all"));
  const float cross = ui::icon_button_width(Icon::Close, nullptr);
  auto pins = ai_.cfg().block_tiers;  // set_pin reloads cfg_
  for (const auto& [b, level] : ai_.cfg().block_effort) pins.try_emplace(b);
  for (const auto& [b, t] : pins) {
    ImGui::PushID(b.c_str());
    const bool known = m == nullptr || !m->snap || m->snap->block(b) != nullptr;
    const float w = ui::row({.name = b, .note = known ? std::string() : std::string(tr("no such block")), .control = combo_w + cross + 4, .icon = Icon::Cube, .note_color = theme::kOrange});
    if (combo("bk", t, tr("by level"), w - cross - 4, &pick, "blocks", b, said(ai_.cfg().block_effort, b), tr("by level"))) ai_.set_pin("blocks", b, pick);
    ImGui::SameLine(0, 4);
    if (ui::icon_button("bk_x", Icon::Close, tr("Remove"))) {
      if (!t.empty()) ai_.set_pin("blocks", b, "");
      if (ai_.cfg().block_effort.contains(b)) ai_.set_effort("blocks", b, "");
    }
    ImGui::PopID();
  }
  if (m != nullptr && m->snap && !m->snap->blocks.empty()) {
    if (ui::row_button("pin_block", Icon::Plus, tr("Choose a block"))) ImGui::OpenPopup("pin_block_menu");
    ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 18, 0), ImVec2(ImGui::GetFontSize() * 30, ImGui::GetFontSize() * 24));
    if (ImGui::BeginPopup("pin_block_menu")) {
      for (const auto& b : m->snap->blocks) {
        if (!pins.contains(b.id) && ImGui::MenuItem(b.id.c_str())) ai_.set_pin("blocks", b.id, ai_.cfg().models.begin()->first);
      }
      ImGui::EndPopup();
    }
  }
  ui::group_end();
}

void AiPages::clients() {
  const std::array<const char*, 2> who = {tr("The chosen AIs"), tr("MCP client")};
  int at = ai_.cfg().mcp() ? 1 : 0;
  ui::group_begin("");
  ui::row({.name = tr("Who answers the agents"), .control = ui::segmented_width(who)});
  if (ui::segmented("mode", who, &at)) ai_.set_mode(at == 1 ? "mcp" : "api");
  const std::array<const char*, 2> client = {tr("Any"), "Claude Code"};
  at = ai_.cfg().mcp_claude_only() ? 1 : 0;
  ui::row({.name = tr("MCP client"), .control = ui::segmented_width(client)});
  if (ui::segmented("client", client, &at)) ai_.set_client(at == 1 ? "claude" : "any");
  if (ai_.cfg().mcp_claude_only()) {
    ui::row({.name = tr("Claude of the same strength as the chosen AIs"), .control = ui::icon_button_width(Icon::Sliders, tr("Set"))});
    if (ui::icon_button("fit_mcp", Icon::Sliders, nullptr, false, tr("Set"))) ai_.fit_mcp_models();
  }
  // On: who starts (the clients of the project, or the one karkas.toml names); none here is said too (ADR 0076).
  bool launch_on = !ai_.cfg().mcp_launch.empty();
  std::string launch_note;
  if (ai_.cfg().mcp_launch == "custom") {
    launch_note = tr("Own command");
  } else if (launch_on && ai_.cfg().mcp_launch != "auto") {
    launch_note = models::mcp_client_name(ai_.cfg().mcp_launch);
  } else if (launch_on) {
    std::vector<std::string> names;
    for (const auto& id : ai_.launch_clients()) names.push_back(models::mcp_client_name(id));
    launch_note = names.empty() ? std::string(tr("no client of this project can start here")) : base::join(names, ", ");
  }
  ui::row({.name = tr("Start the client by itself"), .note = launch_note, .control = ui::switch_width()});
  if (ui::switch_button("mcp_launch", &launch_on)) ai_.set_launch(launch_on);
  ui::group_end();

  ui::group_begin(tr("For a client set up by hand"));
  const std::string snip = models::generic_mcp_snippet(s_.root);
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

void AiPages::draw_form() {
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
  if (const auto* t = is_new ? nullptr : ai_.cfg().tier(api_edit_); t != nullptr && !t->key_env_error.empty()) {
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
  const std::string service = provider_ == 2      ? std::string(tr("MCP client"))
                              : preset_idx_ != 0 ? presets[static_cast<std::size_t>(preset_idx_ - 1)].name
                              : provider_ == 1   ? std::string(tr("Another API like OpenAI's"))
                                                     : std::string(tr("Another API like Anthropic's"));
  if (ImGui::BeginCombo("##api_service", service.c_str(), ImGuiComboFlags_HeightLarge)) {
    for (std::size_t i = 0; i < presets.size(); ++i) {
      const int idx = static_cast<int>(i + 1);
      if (!ImGui::Selectable(presets[i].name.c_str(), provider_ != 2 && preset_idx_ == idx)) continue;
      preset_idx_ = idx;
      provider_ = presets[i].provider == "openai_compat" ? 1 : 0;
      copy_text(url_, presets[i].base_url);
      copy_text(env_, presets[i].api_key_env);
      const auto* disc = ai_.found().find_api(presets[i].id);
      copy_text(model_, disc != nullptr && !disc->default_strong.empty() ? disc->default_strong : presets[i].strong.model);
      live_models_ = disc != nullptr && disc->ready && !disc->models.empty() ? disc->models : std::vector<std::string>{};
      fetch_msg_.clear();
      if (is_new) copy_text(name_, presets[i].id);
    }
    ImGui::Separator();
    for (int p : {1, 0}) {
      if (ImGui::Selectable(p == 1 ? tr("Another API like OpenAI's") : tr("Another API like Anthropic's"), provider_ == p && preset_idx_ == 0)) {
        if (provider_ == 2) model_[0] = '\0';
        provider_ = p;
        preset_idx_ = 0;
      }
    }
    ImGui::Separator();
    if (ImGui::Selectable(tr("MCP client"), provider_ == 2)) {
      if (provider_ != 2) model_[0] = '\0';  // an API model is no model of an MCP client
      provider_ = 2;
      if (mcp_client_[0] == '\0') copy_text(mcp_client_, "generic");
      if (is_new) copy_text(name_, std::string("mcp_") + mcp_client_);
    }
    ImGui::EndCombo();
  }

  if (provider_ == 2) {
    field(tr("Client"));
    const std::string cur = mcp_client_[0] != '\0' ? std::string(mcp_client_) : std::string("generic");
    if (ImGui::BeginCombo("##api_mcp_client", cur == "generic" ? tr("Any MCP client") : models::mcp_client_name(cur).c_str())) {
      for (const auto& k : models::mcp_client_kinds()) {
        const auto* dc = ai_.found().find_client(k.id);
        std::string label = k.id == "generic" ? std::string(tr("Any MCP client")) : k.name;
        if (dc != nullptr && dc->connected && dc->dead_command.empty()) label += std::string(", ") + tr("connected");
        if (!ImGui::Selectable(label.c_str(), k.id == cur)) continue;
        copy_text(mcp_client_, k.id);
        if (is_new && (name_[0] == '\0' || std::string_view(name_).starts_with("mcp_"))) copy_text(name_, "mcp_" + k.id);
        live_models_.clear();
        fetch_msg_.clear();
      }
      ImGui::EndCombo();
    }
  }
  if (is_new) {
    field(tr("Name"));
    ImGui::InputTextWithHint("##api_name", provider_ == 2 ? "mcp_cursor" : "strong, cheap, local", name_, sizeof name_);
  }
  if (provider_ != 2 && preset_idx_ == 0) {
    field(tr("Address"));
    ImGui::InputTextWithHint("##api_url", provider_ == 1 ? "http://127.0.0.1:11434/v1" : "https://api.anthropic.com", url_, sizeof url_);
  }

  std::vector<std::string> suggestions = live_models_;
  std::vector<models::ModelOffer> offers;  // a client's models by the names people use, one line for all that differ in their thinking alone
  if (provider_ == 2) {
    if (offers_of_ != mcp_client_ || offers_at_ != live_models_.size()) {
      project::ModelTier now;
      now.provider = kProviders[2];
      now.mcp_client = offers_of_ = mcp_client_;
      offers_at_ = live_models_.size();
      offers_ = models::model_offers(now);
    }
    offers = offers_;
    suggestions.clear();
    for (const auto& o : offers) suggestions.push_back(o.model);
  }
  if (provider_ != 2 && suggestions.empty()) {
    if (preset_idx_ > 0) {
      const auto& p = presets[static_cast<std::size_t>(preset_idx_ - 1)];
      const auto* disc = ai_.found().find_api(p.id);
      suggestions = disc != nullptr && !disc->models.empty() ? disc->models : p.suggested_models;
    } else if (provider_ == 0) {
      if (const auto* a = models::find_provider_preset("anthropic")) suggestions = a->suggested_models;
    }
  }
  field(provider_ == 2 ? tr("Model (optional)") : tr("Model"));
  const bool can_ask = provider_ == 1 || (provider_ == 2 && (std::string_view(mcp_client_) == "agy" || std::string_view(mcp_client_) == "opencode"));
  const float arrow = suggestions.empty() ? 0.0f : ImGui::GetFrameHeight() + 4;
  const float ask = can_ask ? ui::icon_button_width(Icon::Refresh, nullptr) + 4 : 0.0f;
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - arrow - ask);
  ImGui::InputTextWithHint("##api_model", provider_ == 2 ? tr("the client's own") : suggestions.empty() ? "qwen3-coder" : suggestions.front().c_str(), model_, sizeof model_);
  if (!suggestions.empty()) {
    ImGui::SameLine(0, 4);
    if (ImGui::BeginCombo("##api_models", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
      const auto chosen = models::offered_name(offers, model_);
      for (std::size_t i = 0; i < suggestions.size(); ++i) {
        const auto& mdl = suggestions[i];
        if (offers.empty() ? ImGui::Selectable(mdl.c_str(), mdl == model_) : ImGui::Selectable(offers[i].name.c_str(), offers[i].name == chosen)) copy_text(model_, mdl);
      }
      ImGui::EndCombo();
    }
  }
  if (can_ask) {
    ImGui::SameLine(0, 4);
    ImGui::BeginDisabled(api_fetching_ || (provider_ == 1 && url_[0] == '\0'));
    if (ui::icon_button("fetch", Icon::Refresh, provider_ == 2 ? tr("Ask the client for its models") : tr("Ask the server for its models"))) fetch_models();
    ImGui::EndDisabled();
  }
  if (!fetch_msg_.empty()) said(fetch_msg_, theme::kTextMuted);
  {
    project::ModelTier now;
    now.provider = kProviders[provider_];
    now.mcp_client = mcp_client_;
    auto known = models::effort_levels(now);
    for (const auto& o : offers) {
      if (!o.efforts.empty() && o.name == models::offered_name(offers, model_)) known = o.efforts;
    }
    if (!known.empty() || !effort_.empty()) {
      field(tr("How much it thinks"));
      std::string level;
      if (effort_combo("##api_effort", effort_, tr("as usual"), known, &level)) effort_ = level;
    }
  }

  // The NAME of the variable that holds the key, never the key itself (ADR 0011, 0057): a pasted key is masked
  // at once, refused, and never written or shown.
  const std::string env_in(base::trim(env_));
  if (provider_ != 2 && !(provider_ == 1 && models::is_local_url(url_))) {
    const bool secret = project::looks_like_secret(env_in);
    const std::string def = provider_ == 0 ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY";
    field(tr("Variable with the key"));
    ImGui::InputTextWithHint("##api_env", def.c_str(), env_, sizeof env_, secret ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None);
    if (!env_in.empty() && !project::is_env_var_name(env_in)) {
      said(secret ? tr("This is the key itself. Enter the name of its variable, for example DEEPSEEK_API_KEY.") : tr("A-Z, digits and _, for example MY_API_KEY"), theme::kRed);
    } else {
      const std::string env = env_in.empty() ? def : env_in;
      const char* v = std::getenv(env.c_str());
      const bool set = v != nullptr && *v != '\0';
      said(with_icon(set ? Icon::Check : Icon::Warning, fmt::format(fmt::runtime(set ? tr("{} is set") : tr("{} is not set")), env)), set ? theme::kGreen : theme::kOrange);
    }
  }

  const std::string name = name_;
  const bool name_ok = valid_tier_name(name) && (!is_new || ai_.cfg().tier(name) == nullptr);
  if (!name.empty() && !name_ok) said(tr("name: a-z, 0-9, _ or -, not taken"), theme::kRed);
  const bool key_ok = provider_ == 2 || env_in.empty() || project::is_env_var_name(env_in);  // ADR 0057
  const bool ok = name_ok && key_ok && (provider_ == 2 || model_[0] != '\0');         // an MCP tier needs no model (ADR 0056)
  // Levels, blocks and roles that use it: such an AI cannot be deleted.
  std::vector<std::string> users;
  if (!is_new) {
    const auto by_it = [this](const std::string& t) { return t.substr(0, t.find(':')) == api_edit_; };  // with whatever model
    for (const auto& [lv, t] : ai_.cfg().levels) {
      if (by_it(t)) users.push_back(fmt::format(fmt::runtime(tr("level {}")), lv));
    }
    for (const auto& [blk, t] : ai_.cfg().block_tiers) {
      if (by_it(t)) users.push_back(blk);
    }
    for (const auto& [r, t] : ai_.cfg().roles) {
      if (by_it(t)) users.push_back(tr_role(r));
    }
    if (by_it(ai_.cfg().task_tier)) users.emplace_back(tr("the task at hand"));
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
      auto r = project::write_config_value(s_.root, sec, key, val.empty() ? std::nullopt : std::optional<std::string>(val));
      if (!r) ai_.report(r);
      return static_cast<bool>(r);
    };
    const bool mcp = provider_ == 2;
    const bool saved = put("provider", kProviders[provider_]) && put("model", model_) && put("client", mcp ? mcp_client_ : "") &&
                       put("base_url", mcp ? "" : url_) && put("api_key_env", mcp ? std::string() : env_in) && put("effort", effort_);
    if (saved) ai_.say(fmt::format(fmt::runtime(tr("Saved: {}")), name));
    done = true;
  }
  if (erase) {
    auto r = project::erase_config_section(s_.root, "models." + api_edit_);
    ai_.reload();
    if (!r) {
      ai_.report(std::unexpected(r.error()));
    } else {
      ai_.say(ai_.cfg().tier(api_edit_) != nullptr ? std::string(tr("it is also in ~/.config/karkas/config.toml")) : fmt::format(fmt::runtime(tr("Deleted: {}")), api_edit_));
    }
    done = true;
  }
  if (done) {
    api_edit_.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  if (save || erase) {
    ai_.reload();
    ai_.sync_claude_agents(s_.root, ai_.cfg());
    s_.worker.reload_config();
    ai_.start_scan();
  }
}

}  // namespace kk::gui
