#pragma once
// Colors shared by the panels of karkas-gui.
#include <fmt/format.h>
#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <string>

#include "i18n.hpp"
#include "icons.hpp"
#include "kk/core/platform.hpp"
#include "theme.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/index/index.hpp"

namespace kk::gui {

inline ImVec4 rgb(int r, int g, int b, float a = 1.0f) {
  return ImVec4(static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a);
}

// An agent's role in the language of the interface.
inline std::string tr_role(const std::string& role) {
  if (role == "orchestrator") return tr("orchestrator");
  if (role == "navigator") return tr("navigator");
  if (role == "worker") return tr("worker");
  if (role == "tester") return tr("tester");
  if (role == "designer") return tr("designer");
  if (role == "architect") return tr("architect");
  if (role == "ask") return tr("question");
  return role;
}

// An agent a message may be given to, as a name (docs/adr/0072).
inline std::string agent_title(const std::string& agent) {
  if (agent == "worker") return tr("Worker");
  if (agent == "tester") return tr("Tester");
  if (agent == "architect") return tr("Architect");
  return agent;
}

// Status colors (14.5), bright enough for a dark theme.
inline ImVec4 status_color(const std::string& s) {
  if (s == "passing") return theme::col(theme::kGreen);
  if (s == "failing") return theme::col(theme::kRed);
  if (s == "drift") return theme::col(theme::kPurple);
  if (s == "api_frozen" || s == "tests_ready") return theme::col(theme::kAccentSoft);
  if (s == "implemented") return theme::col(theme::kTeal);
  if (s == "needs_review") return theme::col(theme::kOrange);
  return theme::col(theme::kTextMuted);  // design
}

inline ImVec4 ticket_status_color(const std::string& s) {
  if (s == "closed") return theme::col(theme::kGreen);
  if (s == "escalated") return theme::col(theme::mix(theme::kRed, theme::kOrange, 0.35f));
  if (s == "delegated") return theme::col(theme::kAccentSoft);  // with a member of the team (docs/adr/0065)
  if (s == "waiting") return theme::col(theme::kOrange);
  if (s == "open") return theme::col(theme::kTextMuted);
  return theme::col(theme::kAccentSoft);  // descending, fixing, verifying: agents at work
}

inline ImVec4 link_color(const std::string& kind) {
  if (kind == "data") return theme::col(theme::kAccentSoft);
  if (kind == "event") return theme::col(theme::kOrange);
  if (kind == "call") return theme::col(theme::kTextMuted);
  if (kind == "state") return theme::col(theme::kRed);
  return theme::col(theme::kTextFaint, 0.6f);  // use
}

// The i-th color of a sequence of well-separated hues (golden ratio steps): all equally light and equally
// quiet (OKLCH), so no block shouts over the others (docs/adr/0071).
inline ImVec4 palette_color(std::size_t i, float alpha = 1.0f) {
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

// A color per block: siblings get well-separated hues (shifted per parent), the same in the
// tree, on block backgrounds and on the links that start at the block.
class BlockColors {
 public:
  ImVec4 get(const index::Snapshot& s, std::uint64_t serial, const std::string& id) {
    if (serial != serial_ || colors_ != theme::version()) {
      cache_.clear();
      serial_ = serial;
      colors_ = theme::version();
    }
    auto it = cache_.find(id);
    if (it != cache_.end()) return it->second;
    std::string parent = core::parent_id(id);
    static const std::vector<std::string> none;
    const auto* pb = parent.empty() ? nullptr : s.block(parent);
    const auto& kids = parent.empty() ? s.top_level : (pb != nullptr ? pb->children : none);
    std::size_t idx = 0;
    for (std::size_t i = 0; i < kids.size(); ++i) {
      if (kids[i] == id) idx = i;
    }
    std::size_t shift = parent.empty() ? 0 : static_cast<std::size_t>(core::fnv1a64(parent) % 7);
    return cache_[id] = palette_color(idx + shift);
  }

 private:
  std::map<std::string, ImVec4> cache_;
  std::uint64_t serial_ = ~0ULL;
  unsigned colors_ = 0;
};

// A status dot at the cursor (pulsing yellow while an agent works on the block).
inline void status_dot(const std::string& status, bool active, double pulse) {
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float r = ImGui::GetTextLineHeight() * 0.30f;
  ImVec4 c = active ? theme::col(theme::kYellow, static_cast<float>(0.6 + 0.4 * std::sin(pulse * 5.0))) : status_color(status);
  dl->AddCircleFilled(ImVec2(p.x + r + 1, p.y + ImGui::GetTextLineHeight() * 0.5f), r, ImGui::GetColorU32(c));
  ImGui::Dummy(ImVec2(r * 2 + 4, ImGui::GetTextLineHeight()));
  ImGui::SameLine();
}

// Local time of a unix moment: "14:05" today, "12.11 14:05" this year, "12.11.2025" before; "" for 0.
inline std::string when(std::int64_t unix_s) {
  if (unix_s <= 0) return {};
  std::time_t t = static_cast<std::time_t>(unix_s);
  std::time_t now = std::time(nullptr);
  std::tm a = core::local_tm(t);
  std::tm b = core::local_tm(now);
  char buf[32];
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
    std::strftime(buf, sizeof buf, "%H:%M", &a);
  } else if (a.tm_year == b.tm_year) {
    std::strftime(buf, sizeof buf, "%d.%m %H:%M", &a);
  } else {
    std::strftime(buf, sizeof buf, "%d.%m.%Y", &a);
  }
  return buf;
}

// "just now", "5 min ago", "3 h ago", "yesterday", "4 days ago", then the date; "" for 0.
inline std::string ago(std::int64_t unix_s) {
  if (unix_s <= 0) return {};
  const std::int64_t now = core::unix_now();
  const std::int64_t s = std::max<std::int64_t>(0, now - unix_s);
  if (s < 60) return tr("just now");
  if (s < 3600) return fmt::format(fmt::runtime(tr("{} min ago")), s / 60);
  const std::tm a = core::local_tm(static_cast<std::time_t>(unix_s));
  const std::tm b = core::local_tm(static_cast<std::time_t>(now));
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) return fmt::format(fmt::runtime(tr("{} h ago")), s / 3600);
  const std::int64_t days = std::max<std::int64_t>(1, (s + b.tm_hour * 3600 + b.tm_min * 60) / 86400);
  if (s < 2 * 86400 && (b.tm_yday - a.tm_yday == 1 || (a.tm_year != b.tm_year && days <= 1))) return tr("yesterday");
  if (days < 7) return fmt::format(fmt::runtime(tr("{} d ago")), days);
  return when(unix_s).substr(0, a.tm_year == b.tm_year ? 5 : std::string::npos);
}

// "45 s", "3 min 12 s", "1 h 05 min".
inline std::string duration_text(std::int64_t s) {
  if (s < 0) s = 0;
  if (s < 60) return fmt::format(fmt::runtime(tr("{} s")), s);
  if (s < 3600) return fmt::format(fmt::runtime(tr("{} min {:02} s")), s / 60, s % 60);
  return fmt::format(fmt::runtime(tr("{} h {:02} min")), s / 3600, s % 3600 / 60);
}

inline ImVec4 with_alpha(ImVec4 c, float a) {
  c.w = a;
  return c;
}

// The icon of a block in lists.
inline Icon kind_icon(const std::string& kind, bool open = false) {
  if (kind == "group") return open ? Icon::FolderOpen : Icon::Folder;
  if (kind == "entry") return Icon::Play;
  if (kind == "shared") return Icon::Library;
  return Icon::Cube;
}

}  // namespace kk::gui
