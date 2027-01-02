#include "kk/gui/ui.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/brand.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

namespace {

// A flat clickable item of the status bar.
bool status_item(const std::string& id, const std::string& text, ImVec4 color, const char* tooltip = nullptr) {
  ImVec2 ts = ImGui::CalcTextSize(text.c_str());
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetWindowHeight();
  ImVec2 size(ts.x + 12, h);
  ImGui::SetCursorScreenPos(ImVec2(p.x, ImGui::GetWindowPos().y));
  ImGui::InvisibleButton(id.c_str(), size);
  bool hot = ImGui::IsItemHovered();
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 a = ImGui::GetItemRectMin();
  if (hot) dl->AddRectFilled(a, ImVec2(a.x + size.x, a.y + size.y), theme::with_alpha(theme::kLift, 0.09f));
  dl->AddText(ImVec2(a.x + 6, a.y + (h - ts.y) * 0.5f), ImGui::GetColorU32(color), text.c_str());
  if (hot && tooltip != nullptr) ImGui::SetTooltip("%s", tooltip);
  ImGui::SameLine(0, 2);
  return ImGui::IsItemClicked();
}

float status_item_width(const std::string& text) { return ImGui::CalcTextSize(text.c_str()).x + 14; }

}  // namespace

Ui::Ui(Worker& w, GuiSettings& settings, bool persist, std::filesystem::path root, std::function<void()> wake, Seen seen)
    : s_(w, settings, persist, std::move(root), std::move(wake), std::move(seen)) {}

void Ui::to_front() {
  set_notes_kinds(s_.notes);  // the words of the interface follow the project in front (ADR 0038)
  ImGui::ClearActiveID();     // a field of the last project had the keyboard
  s_.chat.look_again();
}

void Ui::to_back() {
  s_.set_schema_only(false);  // the panels are shared, their places too
  if (s_.notes) editor_.save_notes(true);
}

void Ui::behind() {
  s_.chat.tick();
  terminal_.pump();
}

bool Ui::busy() const {
  const auto m = s_.worker.model();
  return (m && !m->active.empty()) || s_.chat.busy() || s_.run.busy() || header_.busy();
}

void Ui::take_from_library(const std::string& node, const std::string& variant) {
  s_.ask.library_drop = State::Ask::Drop{.node = node, .into = s_.req.scope, .user = "", .variant = variant};
  s_.ask.editor_tab = kSchemaTab;
}

void Ui::open_chat() {
  s_.shown.chat = true;
  s_.ask.chat_box = true;
}

// --- frame ---------------------------------------------------------------------------------

bool Ui::draw(const std::shared_ptr<const Model>& model, const std::function<void()>& under_menu) {
  const Model* m = model && model->snap ? model.get() : nullptr;
  s_.pulse = ImGui::GetTime();
  ai_.poll_scan();
  ai_pages_.poll();
  if (s_.only_looks()) s_.shown.chat = false;  // nobody works here
  s_.tool = ai_.cfg().tool();
  editor_.begin_frame(m);
  if (m != nullptr) {
    canvas_.begin_frame(*m);
    s_.lit.active.clear();
    for (const auto& a : m->active) s_.lit.active.insert(a.block);
    show_work(*m);
  }
  header_.draw(m);
  if (under_menu) under_menu();
  if (s_.only_looks()) draw_look_bar(m);
  if (s_.settings.show_status) draw_status_bar(m);
  if (s_.settings.show_activity) side_.draw_activity_bar(m);
  tiles_.dock_space();
  if (m == nullptr) {
    draw_without_model(model ? model->message : std::string());
    return true;
  }
  loading_since_ = -1;
  library_.take_dropped(*m);
  show_chosen_change(*m);
  // The selected block is gone (removed, renamed): the block of the level shown is selected, at the
  // top the project. Only on a model made for this selection and for the project as it is, never on one that lags behind them.
  if (!s_.req.selected.empty() && m->settled && m->req.selected == s_.req.selected && m->snap->block(s_.req.selected) == nullptr) {
    s_.select(m->snap->block(s_.req.scope) != nullptr ? s_.req.scope : "");
  }
  chat_.follow_selection(*m);
  if (s_.notes) editor_.save_notes(false);
  editor_.draw(*m);
  // A project without blocks is a conversation (ADR 0071): the panels would have nothing to show yet.
  const bool bare = s_.bare(m);
  if (!bare || s_.shown.side != SideView::Explorer) side_.draw(m);
  if (!bare && s_.settings.show_inspector) inspector_.draw(*m);
  else s_.req.agent_view = false;  // nobody looks at it: not made for each block
  terminal_.pump();
  if (!bare) bottom_.draw(*m);
  settings_window_.draw(m);
  if (s_.tool) task_.draw_window(m);
  else chat_.draw_window(m);
  // Esc clears the selection, from any panel; a text field, a menu or a dialog takes it first (docs/adr/0072).
  if (!s_.lit.picked.empty() && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetIO().WantTextInput && !header_.palette_open() &&
      !s_.shown.settings && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
    s_.clear_picks();
  }
  dialogs_.draw(*m);
  if (s_.notes) dialogs_.draw_notes(*m);
  order_windows();
  ui::update_cursor(canvas_.hovered());
  return !m->active.empty() || s_.chat.busy() || ai_.scanning() || ai_pages_.fetching_models() || header_.busy();
}

// The blocks the AI of the user is at, on the schema. A group is what is in it.
void Ui::show_work(const Model& m) {
  auto& lit = s_.lit;
  lit.touched.clear();
  lit.missing.clear();
  if (!s_.tool) return;
  const auto mark = [](std::set<std::string>& into, std::string id) {
    for (; !id.empty(); id = project::parent_id(id)) into.insert(id);
  };
  for (const auto& id : m.work->touched) mark(lit.touched, id);
  if (!m.work->done || m.work->done_is_old) return;
  for (const auto& x : m.work->done->missing) mark(lit.missing, x.block);
}

// Whose this is, under the menu, and the way to have it (docs/adr/0111).
void Ui::draw_look_bar(const Model* m) {
  const float fs = ImGui::GetFontSize();
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kCardBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(fs * 0.8f), std::round(fs * 0.35f)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  const float h = ImGui::GetFrameHeight() + std::round(fs * 0.35f) * 2;
  if (ImGui::BeginViewportSideBar("##look", ImGui::GetMainViewport(), ImGuiDir_Up, h, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollWithMouse)) {
    const auto take = with_icon(Icon::Plus, tr("Take into the project"));
    const float w = ui::button_width(take.c_str());
    const std::string text = with_icon(Icon::Eye, fmt::format(fmt::runtime(tr("{} from the library, only to look at")), s_.seen.library + " (" + s_.seen.variant + ")"));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::col(theme::kTextMuted), "%s", ui::ellipsize(text, ImGui::GetContentRegionAvail().x - w - fs).c_str());
    ImGui::SameLine(ImGui::GetWindowWidth() - w - std::round(fs * 0.8f));
    ImGui::BeginDisabled(m == nullptr);
    if (ui::primary_button(take)) s_.ask.take = true;
    ImGui::EndDisabled();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
}

void Ui::draw_without_model(const std::string& message) {
  if (editor_.begin_window()) {
    if (!message.empty()) {  // what went wrong, in words
      ImGui::SetCursorScreenPos(ImVec2(s_.room.free.min.x + 16, s_.room.free.min.y + 16));
      ui::muted("%s", message.c_str());
    } else {
      draw_loading(s_.room.free);
    }
  }
  ImGui::End();
  side_.draw(nullptr);
  inspector_.draw_empty();
  settings_window_.draw(nullptr);
  if (s_.tool) task_.draw_window(nullptr);
  else chat_.draw_window(nullptr);
  order_windows();
}

// A change chosen in the side bar (or the chat): open the level that shows it, its groups in
// place, and select its first block; once per choice, so the user can look around after.
void Ui::show_chosen_change(const Model& m) {
  const auto& chosen = s_.req.change;
  s_.req.over = s_.lit.ghost;
  if (chosen.empty()) s_.lit.ghost_shown.clear();
  const auto& g = m.ghost;
  if (!s_.lit.ghost || chosen.empty() || g.id != chosen || s_.lit.ghost_shown == chosen || m.req.change != chosen) return;
  s_.lit.ghost_shown = chosen;
  const bool known = g.scope.empty() || m.snap->block(g.scope) != nullptr;
  if (!known || (g.touched.empty() && g.blocks.empty())) return;
  s_.enter(g.scope);
  s_.req.expanded = g.expand;
  if (!g.touched.empty()) s_.select(g.touched.front());
  s_.ask.editor_tab = kSchemaTab;
  s_.ask.fit_next = true;
}

void Ui::draw_loading(const Area& area) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 c((area.min.x + area.max.x) * 0.5f, (area.min.y + area.max.y) * 0.5f);
  if (!anim::enabled()) {
    const char* text = tr("indexing...");
    const ImVec2 s = ImGui::CalcTextSize(text);
    ImGui::SetCursorScreenPos(ImVec2(c.x - s.x * 0.5f, c.y - s.y * 0.5f));
    ui::muted("%s", text);
    return;
  }
  // A quarter of a turn, half a second of rest, the next quarter the same way. It comes up softly: a small
  // project is there before it is seen.
  if (loading_since_ < 0) loading_since_ = s_.pulse;
  const double t = s_.pulse - loading_since_;
  const float size = std::min(fs * 7, std::min(area.w(), area.h()) * 0.5f);
  if (size < fs) return;
  const float alpha = std::clamp(static_cast<float>(t - 0.15) / 0.3f, 0.0f, 1.0f);
  draw_cube(ImGui::GetWindowDrawList(), c, size, anim::steps(t, 0.7f, 0.5f), alpha);
  anim::keep_moving();
}

void Ui::order_windows() {
  // Back to front: the schema, the dockspace with its tiles; floating tiles, the settings and
  // dialogs stay above them whichever was clicked last.
  for (const char* name : {"###dockhost", "###editor"}) {
    if (ImGuiWindow* w = ImGui::FindWindowByName(name)) ImGui::BringWindowToDisplayBack(w);
  }
}

// --- status bar --------------------------------------------------------------------------------

void Ui::draw_status_bar(const Model* m) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  float h = std::round(ImGui::GetFontSize() * 1.65f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kStatusBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::BeginViewportSideBar("##status", vp, ImGuiDir_Down, h, fl)) {
    auto* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    dl->AddLine(wp, ImVec2(wp.x + ImGui::GetWindowWidth(), wp.y), theme::kBorder);
    ImVec4 text = theme::col(theme::kText);
    ImVec4 muted = theme::col(theme::kTextMuted);
    if (m != nullptr) {
      int errors = 0;
      int warnings = 0;
      for (const auto& d : m->snap->drift) {
        if (s_.within(d.block)) (d.severity == "E" ? errors : warnings)++;
      }
      std::string probs = std::string(icon(Icon::Error)) + " " + std::to_string(errors) + "   " + icon(Icon::Warning) + " " +
                          std::to_string(warnings);
      if (status_item("st_problems", probs, errors > 0 ? theme::col(theme::kRed) : text, tr("Problems"))) {
        s_.ask.bottom_tab = "drift";
      }
      // Read-only AI status indicator (all AI configuration lives inside Project -> AI, ADR 0055).
      if (!s_.only_looks()) {
        const AiLink::Status ai = ai_.status();
        if (!ai.ready) {
          if (status_item("st_mode", with_icon(Icon::Warning, ai.text), theme::col(theme::kOrange), ai.detail.empty() ? nullptr : ai.detail.c_str())) {
            ai_.open_pages();
          }
        } else {
          const std::size_t waiting = ai_.cfg().has_mcp_tier() ? ai_.mcp_waiting().size() : 0;
          const std::string label = waiting > 0 ? fmt::format("{} ({} {})", ai.text, waiting, tr("waiting")) : ai.text;
          const float a = static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0));
          if (status_item("st_mode", with_icon(Icon::Chip, label), waiting > 0 ? theme::col(theme::kYellow, a) : text, nullptr)) {
            ai_.open_pages();
          }
        }
      }
      if (!m->active.empty()) {
        float a = static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0));
        if (status_item("st_agents", with_icon(Icon::Agent, fmt::format(fmt::runtime(tr("agents working: {}")), m->active.size())),
                        theme::col(theme::kYellow, a), nullptr)) {
          s_.open_live("");  // follow the agent that works now
        }
      }
      {
        double total = 0;
        for (const auto& r : m->runs) total += r.cost_usd;
        if (total > 0 && !s_.tool && status_item("st_cost", with_icon(Icon::Coins, fmt::format("${:.2f}", total)), text, nullptr)) {
          s_.ask.bottom_tab = "costs";
          s_.settings.show_bottom = true;
        }
      }
      run_.status_item(m);
      if (s_.chat.busy()) {
        float a = static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0));
        std::string t = s_.chat.current_ticket();
        std::string label = t.empty() ? std::string(tr("chat: working")) : fmt::format(fmt::runtime(tr("chat: {}")), t);
        if (status_item("st_chat", with_icon(Icon::Chat, label), theme::col(theme::kYellow, a), nullptr)) s_.shown.chat = true;
      }
      if (!m->message.empty()) status_item("st_msg", m->message, muted);
      // Right side.
      std::string pins = s_.lit.pinned.empty() ? "" : with_icon(Icon::Pin, std::to_string(s_.lit.pinned.size()));
      std::string picks = s_.lit.picked.empty() ? "" : with_icon(Icon::CheckCircle, fmt::format(fmt::runtime(tr("{} selected")), s_.lit.picked.size()));
      std::string opened = m->nested.empty() ? "" : with_icon(Icon::Layers, tr("opened in place"));
      float right = (pins.empty() ? 0 : status_item_width(pins)) + (picks.empty() ? 0 : status_item_width(picks)) +
                    (opened.empty() ? 0 : status_item_width(opened)) + 10;
      ImGui::SameLine(ImGui::GetWindowWidth() - right);
      if (!opened.empty()) status_item("st_open", opened, theme::col(theme::kAccentSoft), nullptr);
      if (!picks.empty() && status_item("st_picks", picks, theme::col(theme::kAccentSoft), (std::string(tr("Click to clear")) + "\n" + base::join(s_.lit.picked, "\n")).c_str())) s_.clear_picks();
      if (!pins.empty() && status_item("st_pins", pins, theme::col(theme::kYellow), tr("Highlighted blocks (click to clear)"))) s_.lit.pinned.clear();
    }
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
}

}  // namespace kk::gui
