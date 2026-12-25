#include "kk/gui/block_look.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"

namespace kk::gui {

std::string tr_role(const std::string& role) {
  if (role == "orchestrator") return tr("orchestrator");
  if (role == "navigator") return tr("navigator");
  if (role == "worker") return tr("worker");
  if (role == "tester") return tr("tester");
  if (role == "designer") return tr("designer");
  if (role == "architect") return tr("architect");
  if (role == "ask") return tr("question");
  if (role == "assistant") return tr("assistant");
  if (role == "librarian") return tr("librarian");
  return role;
}

std::string agent_title(const std::string& agent) {
  if (agent == "worker") return tr("Worker");
  if (agent == "tester") return tr("Tester");
  if (agent == "architect") return tr("Architect");
  return agent;
}

ImVec4 status_color(const std::string& s) {
  if (s == "passing") return theme::col(theme::kGreen);
  if (s == "failing") return theme::col(theme::kRed);
  if (s == "drift") return theme::col(theme::kPurple);
  if (s == "api_frozen" || s == "tests_ready") return theme::col(theme::kAccentSoft);
  if (s == "implemented") return theme::col(theme::kTeal);
  if (s == "needs_review") return theme::col(theme::kOrange);
  return theme::col(theme::kTextMuted);  // design
}

ImVec4 ticket_status_color(const std::string& s) {
  if (s == "closed") return theme::col(theme::kGreen);
  if (s == "escalated") return theme::col(theme::mix(theme::kRed, theme::kOrange, 0.35f));
  if (s == "delegated") return theme::col(theme::kAccentSoft);  // with a member of the team (docs/adr/0065)
  if (s == "waiting") return theme::col(theme::kOrange);
  if (s == "open") return theme::col(theme::kTextMuted);
  return theme::col(theme::kAccentSoft);  // descending, fixing, verifying: agents at work
}

ImVec4 link_color(const std::string& kind) {
  if (kind == "data") return theme::col(theme::kAccentSoft);
  if (kind == "event") return theme::col(theme::kOrange);
  if (kind == "call") return theme::col(theme::kTextMuted);
  if (kind == "state") return theme::col(theme::kRed);
  return theme::col(theme::kTextFaint, 0.6f);  // use
}

ImVec4 palette_color(std::size_t i, float alpha) {
  if (theme::used().vivid_blocks) {  // as they were first
    double v = 0.08 + static_cast<double>(i) * 0.6180339887;
    v -= static_cast<double>(static_cast<long>(v));
    ImVec4 c(0, 0, 0, alpha);
    ImGui::ColorConvertHSVtoRGB(static_cast<float>(v), i % 2 == 0 ? (theme::light() ? 0.85f : 0.62f) : (theme::light() ? 0.70f : 0.48f), theme::light() ? 0.72f : 0.98f, c.x, c.y, c.z);
    return c;
  }
  double h = 0.69 + static_cast<double>(i) * 0.6180339887;
  h -= static_cast<double>(static_cast<long>(h));
  if (theme::light()) return theme::oklch(i % 2 == 0 ? 0.55f : 0.60f, 0.10f, static_cast<float>(h) * 360.0f, alpha);
  return theme::oklch(i % 2 == 0 ? 0.74f : 0.78f, 0.085f, static_cast<float>(h) * 360.0f, alpha);
}

ImVec4 with_alpha(ImVec4 c, float a) {
  c.w = a;
  return c;
}

Icon kind_icon(const std::string& kind, bool open) {
  if (kind == "group") return open ? Icon::FolderOpen : Icon::Folder;
  if (kind == "entry") return Icon::Play;
  if (kind == "shared") return Icon::Library;
  return Icon::Cube;
}

}  // namespace kk::gui
