#include "kk/gui/address_bar.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

// --- toolbar with breadcrumbs ---------------------------------------------------------------

// Address bar like in a file manager: "project / group / group". A click on a part goes
// there; a click on the empty space turns the bar into a text field for a typed path.
float AddressBar::width(const Model& m) const {
  float w = ImGui::CalcTextSize((m.snap->project.empty() ? "root" : m.snap->project).c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
  for (const auto& part : base::split(s_.req.scope, '.')) w += ImGui::CalcTextSize((" / " + part).c_str()).x;
  if (!path_error_.empty()) w += ImGui::CalcTextSize(path_error_.c_str()).x + ImGui::GetFontSize();
  return w;
}

void AddressBar::draw(const Model& m, float w) {
  std::string project = m.snap->project.empty() ? "root" : m.snap->project;
  if (editing_path_) {
    ImGui::SetNextItemWidth(w);
    if (focus_path_) {
      ImGui::SetKeyboardFocusHere();
      focus_path_ = false;
    }
    bool go = ImGui::InputText("##path", path_buf_, sizeof path_buf_,
                               ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (go) {
      navigate(m, path_buf_);
      editing_path_ = false;
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (ImGui::IsItemDeactivated() && !focus_path_)) {
      editing_path_ = false;
    }
    return;
  }
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetFrameHeight();
  ImGui::InvisibleButton("##address", ImVec2(w, h));
  bool clicked = ImGui::IsItemClicked();
  bool bar_hovered = ImGui::IsItemHovered();
  auto* dl = ImGui::GetWindowDrawList();
  const auto& st = ImGui::GetStyle();
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(theme::col(theme::kInputBg, 0.8f * anim::on(ImGui::GetItemID(), bar_hovered, 0.12f))),
                    st.FrameRounding);
  std::vector<std::pair<std::string, std::string>> parts = {{project, ""}};  // label, scope
  std::string acc;
  for (const auto& part : base::split(s_.req.scope, '.')) {
    acc = acc.empty() ? part : acc + "." + part;
    parts.emplace_back(part, acc);
  }
  float x = p.x + st.FramePadding.x;
  float ty = p.y + st.FramePadding.y;
  bool consumed = false;
  // In the tab of one block the way begins there (docs/adr/0111).
  const std::size_t first = std::min(parts.size() - 1, base::split(s_.seen.block, '.').size());
  for (std::size_t i = first; i < parts.size(); ++i) {
    const auto& [label, target] = parts[i];
    ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    ImVec2 a(x - 3, p.y + 2);
    ImVec2 b(x + ts.x + 3, p.y + h - 2);
    bool hot = ImGui::IsMouseHoveringRect(a, b);
    bool last = i + 1 == parts.size();
    if (hot) dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_HeaderHovered), st.FrameRounding);
    dl->AddText(ImVec2(x, ty), ImGui::GetColorU32(theme::col(last || hot ? theme::kText : theme::kTextMuted)), label.c_str());
    if (hot && clicked) {
      s_.enter(target);
      consumed = true;
    }
    x += ts.x;
    if (!last) {
      const char* sep = " / ";
      dl->AddText(ImVec2(x, ty), ImGui::GetColorU32(ImGuiCol_TextDisabled), sep);
      x += ImGui::CalcTextSize(sep).x;
    }
  }
  if (!path_error_.empty()) dl->AddText(ImVec2(x + ImGui::GetFontSize(), ty), ImGui::GetColorU32(theme::col(theme::kRed)), path_error_.c_str());
  if (clicked && !consumed) {
    std::string text = project;
    for (std::size_t i = 1; i < parts.size(); ++i) text += "/" + parts[i].first;
    std::snprintf(path_buf_, sizeof path_buf_, "%s", text.c_str());
    editing_path_ = true;
    focus_path_ = true;
  }
}

void AddressBar::navigate(const Model& m, const std::string& text) {
  auto parts = base::split(base::replace_all(std::string(base::trim(text)), ".", "/"), '/');
  if (!parts.empty() && parts.front() == m.snap->project) parts.erase(parts.begin());
  std::string id = base::join(parts, ".");
  path_error_.clear();
  if (id.empty()) {
    s_.enter("");
    return;
  }
  const auto* b = m.snap->block(id);
  if (b == nullptr) {
    path_error_ = fmt::format(fmt::runtime(tr("no block {}")), id);
  } else if (b->kind == "group") {
    s_.enter(id);
  } else {
    s_.enter(project::parent_id(id));
    s_.select(id);
  }
}

}  // namespace kk::gui
