#include "kk/gui/tier_combo.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/gui/ai_choices.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui {

namespace {

// A line of a list with a quiet word at its right end.
bool line(const std::string& id, const std::string& name, const std::string& note, bool chosen, float indent) {
  if (indent > 0) ImGui::Indent(indent);
  const bool pressed = ImGui::Selectable(fmt::format("{}##{}", name, id).c_str(), chosen);
  if (!note.empty()) {
    const ImVec2 b = ImGui::GetItemRectMax();
    const float w = ImGui::CalcTextSize(note.c_str()).x;
    ImGui::GetWindowDrawList()->AddText(ImVec2(b.x - w - ImGui::GetStyle().ItemSpacing.x * 0.5f, ImGui::GetItemRectMin().y + ImGui::GetStyle().ItemSpacing.y * 0.5f),
                                        ImGui::GetColorU32(theme::col(theme::kTextMuted)), note.c_str());
  }
  if (indent > 0) ImGui::Unindent(indent);
  return pressed;
}

}  // namespace

bool tier_combo(const AiLink& ai, const char* id, const std::string& current, const char* none_label, std::string* out) {
  const std::string preview = current.empty() ? none_label : ai.tier_label(current);
  const float em = ImGui::GetFontSize();
  ImGui::SetNextWindowSizeConstraints(ImVec2(em * 20, 0), ImVec2(em * 36, em * 32));
  if (!ImGui::BeginCombo(id, preview.c_str(), ImGuiComboFlags_HeightLarge)) return false;
  const auto groups = ai.choices();
  // As wide as the widest line with its quiet word.
  float widest = 0;
  for (const auto& g : groups) {
    for (const auto& m : g.models) {
      const auto& note = m.note.empty() ? g.lack : m.note;
      widest = std::max(widest, ImGui::CalcTextSize(m.name.c_str()).x + (note.empty() ? 0.0f : ImGui::CalcTextSize(note.c_str()).x + em * 1.5f) + em * 1.2f);
    }
  }
  const float top = ImGui::GetCursorPosY();
  ImGui::Dummy(ImVec2(widest, 0));
  ImGui::SetCursorPosY(top);
  bool changed = false;
  if (line("none", none_label, "", current.empty(), 0) && !current.empty()) {
    out->clear();
    changed = true;
  }
  for (const auto& g : groups) {
    // The name of a connection is said where there is more than one; a connection with one model of its name is that line.
    const bool headed = (groups.size() > 1 || !g.lack.empty() || ai.cfg().tool()) && !(g.models.size() == 1 && g.models.front().name == g.title);
    ImGui::Separator();
    if (headed) ui::muted("%s", (g.title + (g.lack.empty() ? "" : ", " + g.lack)).c_str());
    for (const auto& m : g.models) {
      const bool on = m.means(current);
      ImGui::BeginDisabled(!m.usable);
      if (line(m.tier, m.name, headed || g.lack.empty() ? m.note : g.lack, on, headed ? em * 0.8f : 0) && !on) {
        *out = m.tier;
        changed = true;
      }
      ImGui::EndDisabled();
    }
  }
  ImGui::EndCombo();
  return changed;
}

std::string effort_name(const std::string& level) {
  if (level == "none") return tr("no thinking");
  if (level == "minimal") return tr("minimal");
  if (level == "low") return tr("low");
  if (level == "medium") return tr("medium");
  if (level == "high") return tr("high");
  if (level == "xhigh") return tr("very high");
  if (level == "max") return tr("the highest");
  return level;
}

bool effort_combo(const char* id, const std::string& current, const char* none_label, const std::vector<std::string>& levels, std::string* out) {
  bool changed = false;
  const float em = ImGui::GetFontSize();
  ImGui::SetNextWindowSizeConstraints(ImVec2(em * 19, 0), ImVec2(em * 19, em * 32));
  if (!ImGui::BeginCombo(id, current.empty() ? none_label : effort_name(current).c_str(), ImGuiComboFlags_HeightLarge)) return false;
  // What this is, said where it is chosen: the word on the field alone does not tell it.
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("How long the model thinks before it answers. More: a hard task comes out better, but it takes longer and costs more."));
  ImGui::PopTextWrapPos();
  ImGui::Separator();
  if (ImGui::Selectable(none_label, current.empty())) {
    *out = "";
    changed = !current.empty();
  }
  ImGui::Separator();
  for (const auto& level : levels) {
    if (ImGui::Selectable(effort_name(level).c_str(), current == level)) {
      *out = level;
      changed = current != level;
    }
  }
  ImGui::EndCombo();
  return changed;
}

}  // namespace kk::gui
