#include "kk/gui/project_tabs.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "kk/gui/anim.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui {

namespace {

// One tab in the room between a and b. True when it was clicked; `close`: its cross, or the middle button.
bool tab(const ProjectTab& t, ImVec2 a, ImVec2 b, bool on, bool* close) {
  const float fs = ImGui::GetFontSize(), pad = std::round(fs * 0.7f), y = a.y + std::round((b.y - a.y - fs) * 0.5f);
  auto* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(t.id.c_str());
  ImGui::SetCursorScreenPos(a);
  ImGui::SetNextItemAllowOverlap();
  const bool pressed = ImGui::InvisibleButton("project", ImVec2(b.x - a.x, b.y - a.y));
  // Also while the button is down: else the cross of a tab that is not in front is gone before it is let go.
  const bool hot = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) *close = true;
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", t.busy ? ui::tip(t.tip.c_str(), tr("Work goes on here")).c_str() : t.tip.c_str());
  const float lit = anim::on(ImGui::GetID("lit"), on, 0.14f);
  if (lit > 0) dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kHeaderBg, lit)), 7.0f, ImDrawFlags_RoundCornersTop);
  if (!on && hot) dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::with_alpha(theme::kLift, 0.06f)), 7.0f, ImDrawFlags_RoundCornersTop);
  if (on) dl->AddRectFilled(ImVec2(a.x + 7, a.y), ImVec2(b.x - 7, a.y + 2), ImGui::GetColorU32(theme::col(theme::kAccent)));
  const float cross = ui::icon_button_width(Icon::Close, nullptr);
  const bool crossed = on || hot;
  dl->AddText(ImVec2(a.x + pad, y), ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kTextMuted)), icon(t.icon));
  const float x = a.x + pad + std::round(fs * 1.5f);
  float end = b.x - (crossed ? cross + 2 : pad);
  if (t.busy) {
    end -= fs * 0.9f;
    dl->AddCircleFilled(ImVec2(end + fs * 0.45f, a.y + (b.y - a.y) * 0.5f), fs * 0.22f, ImGui::GetColorU32(theme::col(theme::kYellow)));
  }
  dl->AddText(ImVec2(x, y), ImGui::GetColorU32(theme::col(on ? theme::kText : theme::kTextMuted)), ui::ellipsize(t.name, std::max(1.0f, end - x)).c_str());
  if (crossed) {
    ImGui::SetCursorScreenPos(ImVec2(b.x - cross - 2, a.y + std::round((b.y - a.y - fs - 8) * 0.5f)));
    if (ui::icon_button("close", Icon::Close, tr("Close the project"))) *close = true;
  }
  ImGui::PopID();
  return pressed;
}

}  // namespace

std::optional<TabAct> ProjectTabs::draw(const std::vector<ProjectTab>& tabs, std::size_t shown) {
  std::optional<TabAct> act;
  const float fs = ImGui::GetFontSize(), h = std::round(fs * 2.1f);
  // The strip is there when there is more to choose from than what is shown.
  if (tabs.size() > 1 || (tabs.size() == 1 && shown == tabs.size())) {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kStatusBg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::BeginViewportSideBar("##projects", ImGui::GetMainViewport(), ImGuiDir_Up, h, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (open) {
      const ImVec2 o = ImGui::GetWindowPos();
      const float plus = ui::icon_button_width(Icon::Plus, nullptr) + 8, left = o.x + std::round(fs * 0.4f);
      const float room = ImGui::GetWindowWidth() - (left - o.x) - plus;
      const float w = std::floor(std::clamp(room / static_cast<float>(tabs.size()), fs * 3, fs * 15));
      float x = left;
      for (std::size_t i = 0; i < tabs.size(); ++i, x += w) {
        bool close = false;
        if (tab(tabs[i], ImVec2(x, o.y + 3), ImVec2(x + w - 2, o.y + h), i == shown, &close) && i != shown) act = {TabAct::Show, i};
        if (close) asked_ = tabs[i].id;
      }
      ImGui::SetCursorScreenPos(ImVec2(x + 2, o.y + std::round((h - fs - 8) * 0.5f)));
      if (shown < tabs.size() && ui::icon_button("another", Icon::Plus, tr("Another project"))) act = {TabAct::Another, 0};
    }
    ImGui::End();
  }
  const auto of = [&](const std::string& id) { return std::ranges::find(tabs, id, &ProjectTab::id); };
  if (const auto it = of(std::exchange(asked_, {})); it != tabs.end()) {
    if (!it->busy) return TabAct{TabAct::Close, static_cast<std::size_t>(it - tabs.begin())};
    doubted_ = it->id;
  }
  const auto it = of(doubted_);
  if (it == tabs.end()) return act;
  const char* popup = "###close_project";
  if (!ImGui::IsPopupOpen(popup)) ImGui::OpenPopup(popup);
  ui::dialog_size(ImVec2(28, 0), ImVec2(18, 0));
  if (ImGui::BeginPopupModal((it->name + popup).c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + fs * 26);
    ImGui::TextUnformatted(tr("Agents or a program work in this project. Close it and stop them?"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    const bool stop = ImGui::Button(tr("Close and stop"));
    ui::same_line_if_fits(ui::button_width(tr("Keep it open")));
    const bool keep = ImGui::Button(tr("Keep it open")) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (stop) act = {TabAct::Close, static_cast<std::size_t>(it - tabs.begin())};
    if (stop || keep) {
      doubted_.clear();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  return act;
}

}  // namespace kk::gui
