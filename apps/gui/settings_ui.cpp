#include "settings_ui.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "anim.hpp"
#include "theme.hpp"
#include "widgets.hpp"

namespace kk::gui::ui {

namespace {

struct Group {
  ImDrawListSplitter layers;  // the box is drawn under the rows when its height is known
  ImVec2 at;
  float width = 0;
  float y = 0;  // where the next row starts
  bool first = true;
};
Group g_group;

float pad() { return std::round(ImGui::GetFontSize() * 1.0f); }

void line_before() {
  if (!std::exchange(g_group.first, false)) {
    ImGui::GetWindowDrawList()->AddLine(ImVec2(g_group.at.x + pad(), g_group.y), ImVec2(g_group.at.x + g_group.width - pad(), g_group.y),
                                        ImGui::GetColorU32(theme::col(theme::kBorder)));
  }
}

}  // namespace

void group_begin(const char* title, float width) {
  const float em = ImGui::GetFontSize();
  if (title != nullptr && *title != '\0') {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(theme::title_font(), em, p, ImGui::GetColorU32(theme::col(theme::kText)), title);
    ImGui::Dummy(ImVec2(1, std::round(em * 1.2f)));
  }
  auto* dl = ImGui::GetWindowDrawList();
  g_group.layers.Split(dl, 2);
  g_group.layers.SetCurrentChannel(dl, 1);
  g_group.at = ImGui::GetCursorScreenPos();
  g_group.width = width > 0 ? width : ImGui::GetContentRegionAvail().x;
  g_group.y = g_group.at.y;
  g_group.first = true;
}

void group_end() {
  const float em = ImGui::GetFontSize();
  auto* dl = ImGui::GetWindowDrawList();
  g_group.layers.SetCurrentChannel(dl, 0);
  const ImVec2 b(g_group.at.x + g_group.width, std::max(g_group.y, g_group.at.y + 1));
  dl->AddRectFilled(g_group.at, b, ImGui::GetColorU32(theme::col(theme::kCardBg, 0.55f)), 8.0f);
  dl->AddRect(g_group.at, b, ImGui::GetColorU32(theme::col(theme::kBorder)), 8.0f);
  g_group.layers.Merge(dl);
  ImGui::SetCursorScreenPos(g_group.at);
  ImGui::Dummy(ImVec2(g_group.width, b.y - g_group.at.y + std::round(em * 1.1f)));
}

float row(const Row& r) {
  const float em = ImGui::GetFontSize();
  const float fh = ImGui::GetFrameHeight();
  const bool note = !r.note.empty();
  const float icon_w = r.icon == Icon::Count ? 0.0f : std::round(em * 2.0f);
  const bool under = r.control > 0 && g_group.width < r.control + em * 12;
  const float head = std::round(note ? em * 3.7f : em * 3.0f);
  const float h = head + (under ? fh + std::round(em * 0.6f) : 0.0f);
  line_before();
  auto* dl = ImGui::GetWindowDrawList();
  const float x = g_group.at.x + pad();
  const float room = g_group.width - pad() * 2 - icon_w - (under || r.control <= 0 ? 0.0f : r.control + em);
  const float lh = std::round(em * 1.45f);
  const float ty = g_group.y + std::round((head - (note ? lh + em : em)) * 0.5f);
  if (icon_w > 0) {
    dl->AddText(ImVec2(x, g_group.y + std::round((head - em) * 0.5f)), ImGui::GetColorU32(theme::col(r.icon_color != 0 ? r.icon_color : theme::kTextMuted)),
                icon(r.icon));
  }
  dl->AddText(ImVec2(x + icon_w, ty), ImGui::GetColorU32(theme::col(r.on ? theme::kText : theme::kTextMuted)), ellipsize(r.name, room).c_str());
  if (note) {
    const std::string shown = ellipsize(r.note, room);
    dl->AddText(ImVec2(x + icon_w, ty + lh), ImGui::GetColorU32(theme::col(r.note_color != 0 ? r.note_color : theme::kTextMuted)), shown.c_str());
    if (shown != r.note && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(x, ty + lh), ImVec2(x + icon_w + room, ty + lh + em))) {
      ImGui::SetTooltip("%s", r.note.c_str());
    }
  }
  const float w = under ? std::min(r.control, g_group.width - pad() * 2 - icon_w) : r.control;
  ImGui::SetCursorScreenPos(under ? ImVec2(x + icon_w, g_group.y + head)
                                  : ImVec2(g_group.at.x + g_group.width - pad() - w, g_group.y + std::round((head - fh) * 0.5f)));
  g_group.y += h;
  return w;
}

bool row_button(const char* id, Icon ic, const char* text) {
  const float em = ImGui::GetFontSize();
  const float h = std::round(em * 2.8f);
  line_before();
  const ImVec2 a(g_group.at.x, g_group.y);
  const ImVec2 b(a.x + g_group.width, a.y + h);
  ImGui::SetCursorScreenPos(a);
  const bool pressed = ImGui::InvisibleButton(id, ImVec2(g_group.width, h));
  hand_on_hover();
  auto* dl = ImGui::GetWindowDrawList();
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
  if (hot > 0.01f) dl->AddRectFilled(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), ImGui::GetColorU32(theme::col(theme::kHover, hot)), 7.0f);
  const ImU32 c = ImGui::GetColorU32(theme::col(theme::mix(theme::kAccentSoft, IM_COL32_WHITE, hot * 0.35f)));
  const float ty = a.y + std::round((h - em) * 0.5f);
  dl->AddText(ImVec2(a.x + pad(), ty), c, icon(ic));
  dl->AddText(ImVec2(a.x + pad() + std::round(em * 2.0f), ty), c, text);
  g_group.y += h;
  return pressed;
}

float row_free_begin() {
  line_before();
  const float p = pad();
  ImGui::SetCursorScreenPos(ImVec2(g_group.at.x + p, g_group.y + std::round(p * 0.8f)));
  ImGui::BeginGroup();
  return g_group.width - p * 2;
}

void row_free_end() {
  ImGui::EndGroup();
  g_group.y = ImGui::GetItemRectMax().y + std::round(pad() * 0.8f);
}

float switch_width() { return std::round(ImGui::GetFontSize() * 2.5f); }

bool switch_button(const char* id, bool* on) {
  const float em = ImGui::GetFontSize();
  const float w = switch_width();
  const float h = std::round(em * 1.4f);
  const float fh = ImGui::GetFrameHeight();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, fh));
  if (pressed) *on = !*on;
  hand_on_hover();
  const float t = anim::on(ImGui::GetItemID(), *on, 0.16f);
  const float hot = anim::on(ImGui::GetID((std::string(id) + "_hot").c_str()), ImGui::IsItemHovered(), 0.12f);
  auto* dl = ImGui::GetWindowDrawList();
  const ImVec2 a(p.x, p.y + std::round((fh - h) * 0.5f));
  const ImVec2 b(a.x + w, a.y + h);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::mix(theme::kBorderStrong, theme::kAccent, t), IM_COL32_WHITE, hot * 0.08f))), h * 0.5f);
  const float r = h * 0.5f - 3.0f;
  dl->AddCircleFilled(ImVec2(a.x + h * 0.5f + (w - h) * t, a.y + h * 0.5f), r, ImGui::GetColorU32(theme::col(theme::mix(theme::kText, IM_COL32_WHITE, t))));
  return pressed;
}

float segmented_width(std::span<const char* const> words) {
  float w = 4;
  for (const char* t : words) w += ImGui::CalcTextSize(t).x + std::round(ImGui::GetFontSize() * 1.6f);
  return w;
}

bool segmented(const char* id, std::span<const char* const> words, int* at) {
  const float em = ImGui::GetFontSize();
  const float fh = ImGui::GetFrameHeight();
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float w = segmented_width(words);
  const ImVec2 b(a.x + w, a.y + fh);
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kInputBg)), 6.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::kBorder)), 6.0f);
  ImGui::PushID(id);
  std::vector<float> xs;
  float x = a.x + 2;
  for (const char* t : words) {
    xs.push_back(x);
    x += ImGui::CalcTextSize(t).x + std::round(em * 1.6f);
  }
  xs.push_back(x);
  const auto cur = static_cast<std::size_t>(std::clamp(*at, 0, static_cast<int>(words.size()) - 1));
  const float l = a.x + anim::to(ImGui::GetID("l"), xs[cur] - a.x, 0.18f);
  const float r = a.x + anim::to(ImGui::GetID("r"), xs[cur + 1] - a.x, 0.18f);
  dl->AddRectFilled(ImVec2(l, a.y + 2), ImVec2(r, b.y - 2), ImGui::GetColorU32(theme::col(theme::kSelected)), 5.0f);
  dl->AddRect(ImVec2(l, a.y + 2), ImVec2(r, b.y - 2), ImGui::GetColorU32(theme::col(theme::kAccentSoft, 0.45f)), 5.0f);
  bool changed = false;
  for (std::size_t i = 0; i < words.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    ImGui::SetCursorScreenPos(ImVec2(xs[i], a.y));
    if (ImGui::InvisibleButton("w", ImVec2(xs[i + 1] - xs[i], fh)) && i != cur) {
      *at = static_cast<int>(i);
      changed = true;
    }
    hand_on_hover();
    const bool lit = i == cur || ImGui::IsItemHovered();
    dl->AddText(ImVec2(xs[i] + std::round(em * 0.8f), a.y + std::round((fh - em) * 0.5f)), ImGui::GetColorU32(theme::col(lit ? theme::kText : theme::kTextMuted)),
                words[i]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

}  // namespace kk::gui::ui
