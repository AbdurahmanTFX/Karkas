#include "kk/gui/tier_combo.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <string>
#include <vector>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

bool tier_combo(const AiLink& ai, const char* id, const std::string& current, const char* none_label, std::string* out) {
  bool changed = false;
  std::string preview = current.empty() ? none_label : ai.tier_label(current);
  if (ImGui::BeginCombo(id, preview.c_str(), ImGuiComboFlags_HeightLarge)) {
    if (ImGui::Selectable(none_label, current.empty())) {
      *out = "";
      changed = !current.empty();
    }
    bool has_mcp = false;
    bool has_api = false;
    for (const auto& [_, t] : ai.cfg().models) {
      if (t.is_mcp()) has_mcp = true;
      else has_api = true;
    }
    auto draw_group = [&](bool want_mcp) {
      for (const auto& [name, t] : ai.cfg().models) {
        if (t.is_mcp() != want_mcp || !t.of.empty()) continue;
        // Both MCP tiers and API tiers are selectable; only Claude Code subagent mode restricts to Claude models.
        bool usable = !ai.cfg().mcp() || !ai.cfg().mcp_claude_only() || t.is_mcp() || !t.claude_model().empty();
        std::string label =
            ai.tier_label(name) + (usable ? "" : std::string(", ") + tr("not a Claude model"));
        ImGui::BeginDisabled(!usable);
        if (ImGui::Selectable(label.c_str(), current == name)) {
          *out = name;
          changed = current != name;
        }
        // Its other models, under it (docs/adr/0109).
        for (const auto& o : ai.offers(name)) {
          const std::string with = project::with_model(name, o.model);
          const auto* now = ai.cfg().tier(current);
          const bool on = current == with || (now != nullptr && now->of == name && ai.model_name(current) == o.name);
          if (ImGui::Selectable(fmt::format("      {}##{}", o.name, with).c_str(), on) && !on) {
            *out = with;
            changed = true;
          }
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
  if (!ImGui::BeginCombo(id, current.empty() ? none_label : effort_name(current).c_str(), ImGuiComboFlags_HeightLarge)) return false;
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
