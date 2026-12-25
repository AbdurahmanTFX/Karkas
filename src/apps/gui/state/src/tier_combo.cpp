#include "kk/gui/tier_combo.hpp"

#include <imgui.h>

#include <string>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"

namespace kk::gui {

bool tier_combo(const AiLink& ai, const char* id, const std::string& current, const char* none_label, std::string* out) {
  bool changed = false;
  std::string preview = current.empty() ? none_label : ai.tier_label(current);
  if (ImGui::BeginCombo(id, preview.c_str())) {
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
        if (t.is_mcp() != want_mcp) continue;
        // Both MCP tiers and API tiers are selectable; only Claude Code subagent mode restricts to Claude models.
        bool usable = !ai.cfg().mcp() || !ai.cfg().mcp_claude_only() || t.is_mcp() || !t.claude_model().empty();
        std::string label =
            ai.tier_label(name) + (usable ? "" : std::string(", ") + tr("not a Claude model"));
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

}  // namespace kk::gui
