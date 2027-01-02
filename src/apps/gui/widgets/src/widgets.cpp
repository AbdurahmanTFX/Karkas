#include "kk/gui/widgets.hpp"

#include <fmt/format.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <cstdarg>

#include "kk/gui/anim.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/dialog_fit.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace kk::gui::ui {

namespace {

// The tool bar being drawn (tool_row_begin .. tool_row_end).
struct Row {
  bool on = false;
  bool wrapped = false;  // it took a second row
  float start = 0;       // the left edge of the bar
  float limit = 0;       // the right edge of the panel's content
  float needed = 0;      // the width of the bar on one row
} g_row;

}  // namespace

void tool_row_begin() {
  g_row = {};
  g_row.on = true;
  g_row.start = ImGui::GetCursorScreenPos().x;
  g_row.limit = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
}

float tool_row_end() {
  g_row.on = false;
  return g_row.wrapped ? g_row.needed : ImGui::GetItemRectMax().x - g_row.start;
}

void tool_fit(float width) {
  if (!g_row.on) return;
  g_row.needed += width + ImGui::GetStyle().ItemSpacing.x;
  float x = ImGui::GetCursorScreenPos().x;
  if (x > g_row.start + 1 && x + width > g_row.limit) {
    ImGui::NewLine();
    g_row.wrapped = true;
  }
}

namespace {

// A button whose colors glide. `edge`: a thin border (buttons with a text), else flat (icons alone).
bool flat_button(const char* label, ImVec2 pad, bool on, bool edge) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (w->SkipItems) return false;
  const ImGuiID id = w->GetID(label);
  const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
  const ImVec2 pos = w->DC.CursorPos;
  const ImVec2 size(ts.x + pad.x * 2, ts.y + pad.y * 2);
  const ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
  ImGui::ItemSize(size, pad.y);
  if (!ImGui::ItemAdd(bb, id)) return false;
  bool hovered = false;
  bool held = false;
  const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
  const float h = anim::on(id, hovered, 0.12f);
  const float sel = anim::on(ImHashStr("on", 0, id), on, 0.16f);
  const float press = anim::on(ImHashStr("held", 0, id), held, 0.08f);
  ImVec4 bg = edge ? theme::col(theme::kCardBg) : theme::col(theme::kLift, 0.0f);
  auto lerp = [](ImVec4 a, ImVec4 b, float t) { return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t); };
  bg = edge ? lerp(bg, theme::col(theme::mix(theme::kCardBg, theme::kLift, 0.09f)), h) : theme::col(theme::kLift, 0.09f * h);
  bg = lerp(bg, theme::col(theme::kAccentSoft, 0.13f + 0.06f * h), sel);
  bg = lerp(bg, theme::col(theme::kAccentSoft, 0.28f), press);
  const float rounding = ImGui::GetStyle().FrameRounding;
  ImGui::RenderNavCursor(bb, id);
  w->DrawList->AddRectFilled(bb.Min, bb.Max, ImGui::GetColorU32(bg), rounding);
  const ImVec4 line = lerp(theme::col(theme::mix(theme::kBorder, theme::kBorderStrong, edge ? 0.5f + 0.5f * h : 0.0f)), theme::col(theme::kAccentSoft, 0.45f), sel);
  if (edge || sel > 0.01f) w->DrawList->AddRect(bb.Min, bb.Max, ImGui::GetColorU32(ImVec4(line.x, line.y, line.z, edge ? line.w : line.w * sel)), rounding);
  const ImU32 idle = edge ? theme::kText : theme::mix(theme::kTextMuted, theme::kText, 0.35f);
  const ImU32 text = theme::mix(theme::mix(idle, theme::kLift, h), theme::kAccentSoft, sel);
  ImGui::PushStyleColor(ImGuiCol_Text, text);
  ImGui::RenderTextClipped(ImVec2(bb.Min.x + pad.x, bb.Min.y + pad.y), ImVec2(bb.Max.x - pad.x + 1, bb.Max.y), label, nullptr, &ts);
  ImGui::PopStyleColor();
  return pressed;
}

}  // namespace

bool icon_button(const char* id, Icon icon_id, const char* tooltip, bool on, const char* text) {
  const bool has_text = text != nullptr && *text != '\0';
  std::string label = has_text ? with_icon(icon_id, text) : std::string(icon(icon_id));
  const ImVec2 pad(has_text ? 8.0f : 6.0f, 4.0f);
  tool_fit(ImGui::CalcTextSize(label.c_str()).x + pad.x * 2);
  label += "##";
  label += id;
  bool r = flat_button(label.c_str(), pad, on, has_text);
  // Also while it is disabled: an icon alone must always say what it is.
  if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", tooltip);
  }
  return r;
}

std::string tip(const char* what, const char* more) { return std::string(what) + "\n" + more; }

float icon_button_width(Icon icon_id, const char* text) {
  return ImGui::CalcTextSize(text != nullptr && *text != '\0' ? with_icon(icon_id, text).c_str() : icon(icon_id)).x +
         (text != nullptr && *text != '\0' ? 16.0f : 12.0f);
}

float button_width(const char* text) { return ImGui::CalcTextSize(text, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2; }

float pill_width(const char* text) { return ImGui::CalcTextSize(icon(Icon::Dot)).x + 2 + ImGui::CalcTextSize(text).x; }

bool toggle(const char* id, Icon icon_id, const char* tooltip, bool* v) {
  bool clicked = icon_button(id, icon_id, tooltip, *v);
  if (clicked) *v = !*v;
  return clicked;
}

void panel_title(const char* text, float reserve) {
  ImGui::PushFont(theme::heading_font());
  ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kTextMuted));
  if (reserve < 0) {
    ImGui::TextUnformatted(text);
  } else {
    float room = ImGui::GetContentRegionAvail().x - reserve - ImGui::GetStyle().ItemSpacing.x;
    if (room > ImGui::GetFontSize()) {
      ImGui::TextUnformatted(ellipsize(text, room).c_str());
    } else {
      ImGui::Dummy(ImVec2(1, ImGui::GetTextLineHeight()));  // no room: the buttons only
    }
  }
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

bool section(const char* label, bool default_open) {
  // The text and the triangle of the header are drawn here: a thin chevron that turns, a quiet title.
  ImGui::PushFont(theme::heading_font());
  ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 6));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
  const ImVec2 top = ImGui::GetCursorScreenPos();
  bool open = ImGui::CollapsingHeader(label, default_open ? ImGuiTreeNodeFlags_DefaultOpen : 0);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(4);
  const ImGuiID id = ImGui::GetItemID();
  const ImVec2 b = ImGui::GetItemRectMax();
  const ImVec2 a(top.x, ImGui::GetItemRectMin().y);
  const float h = anim::on(id, ImGui::IsItemHovered(), 0.12f);
  const float o = anim::on(ImHashStr("open", 0, id), open, 0.16f);
  auto* dl = ImGui::GetWindowDrawList();
  const float right = a.x + ImGui::GetContentRegionAvail().x;
  dl->AddLine(ImVec2(a.x, a.y), ImVec2(right, a.y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  if (h > 0.01f) dl->AddRectFilled(ImVec2(a.x, a.y + 2), ImVec2(right, b.y - 1), ImGui::GetColorU32(theme::col(theme::kLift, 0.04f * h)), 4.0f);
  const float fs = ImGui::GetFontSize();
  const ImU32 col = ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kText, h)));
  chevron(dl, ImVec2(a.x + fs * 0.55f, (a.y + b.y) * 0.5f), fs * 0.75f, o, col);
  const char* end = ImGui::FindRenderedTextEnd(label);
  const std::string shown = ellipsize(std::string(label, end), right - a.x - fs * 1.35f);
  dl->AddText(ImVec2(a.x + fs * 1.35f, a.y + (b.y - a.y - fs) * 0.5f), col, shown.c_str());
  ImGui::PopFont();
  return open;
}

void badge(const std::string& text, ImVec4 bg, ImVec4 fg) {
  if (theme::light()) {  // a word in the color of its own ground is hard to read there
    bg.w *= 0.6f;
    fg = theme::col(theme::mix(ImGui::ColorConvertFloat4ToU32(fg), theme::kText, 0.35f));
  }
  ImVec2 ts = ImGui::CalcTextSize(text.c_str());
  float h = ImGui::GetTextLineHeight();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImVec2 size(ts.x + h * 0.9f, h + 4);
  p.y -= 2;
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(bg), 5.0f);
  dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(ImVec4(fg.x, fg.y, fg.z, fg.w * 0.28f)), 5.0f);
  dl->AddText(ImVec2(p.x + h * 0.45f, p.y + 2), ImGui::GetColorU32(fg), text.c_str());
  ImGui::Dummy(ImVec2(size.x, h));
}

float chip_width(const std::string& text) { return ImGui::CalcTextSize(text.c_str()).x + std::round(ImGui::GetFontSize() * 1.2f); }

bool chip(const char* id, const std::string& text, ImU32 color, const char* tooltip, float height) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 size(chip_width(text), height > 0 ? height : std::round(fs * 1.6f));
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(id, size);
  const bool clicked = ImGui::IsItemClicked();
  const float h = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
  const ImVec4 c = theme::col(color);
  auto* dl = ImGui::GetWindowDrawList();
  const ImVec2 b(p.x + size.x, p.y + size.y);
  dl->AddRectFilled(p, b, ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, 0.13f + 0.10f * h)), 6.0f);
  dl->AddRect(p, b, ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, 0.42f + 0.3f * h)), 6.0f);
  dl->AddText(ImVec2(p.x + (size.x - ImGui::CalcTextSize(text.c_str()).x) * 0.5f, p.y + (size.y - fs) * 0.5f), ImGui::GetColorU32(c), text.c_str());
  if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tooltip);
  return clicked;
}

void count_badge(ImDrawList* dl, ImVec2 rc, const char* text) {
  ImFont* f = theme::heading_font();
  const float fs = f->FontSize * ImGui::GetIO().FontGlobalScale * 0.95f;
  const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);
  const ImVec2 a(std::round(rc.x - ts.x - 12), std::round(rc.y - fs * 0.5f - 3));
  const ImVec2 b(rc.x, a.y + fs + 6);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kCardHead)), 4.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::kBorderStrong)), 4.0f);
  dl->AddText(f, fs, ImVec2(a.x + 6, a.y + 3), ImGui::GetColorU32(theme::col(theme::kTextMuted)), text);
}

void progress(const char* id, float fraction, ImU32 color, float width) {
  const float h = std::max(5.0f, std::round(ImGui::GetFontSize() * 0.38f));
  const float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(w, h));
  const float f = anim::to(ImGui::GetID(id), std::clamp(fraction, 0.0f, 1.0f), 0.35f, 0.0f);
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(theme::col(theme::mix(theme::kEditorBg, theme::kBorderStrong, 0.5f))), h * 0.5f);
  if (f > 0.005f) dl->AddRectFilled(p, ImVec2(p.x + std::max(h, w * f), p.y + h), ImGui::GetColorU32(theme::col(color)), h * 0.5f);
}

ImU32 filled(ImU32 color) { return theme::light() ? color : theme::mix(color, IM_COL32_BLACK, 0.4f); }

bool primary_button(const std::string& label, ImVec2 size, ImU32 fill) {
  if (fill == 0) fill = theme::kAccent;
  const ImGuiID id = ImGui::GetID(label.c_str());
  const float h = anim::to(ImHashStr("primary", 0, id), ImGui::GetCurrentContext()->HoveredIdPreviousFrame == id ? 1.0f : 0.0f, 0.12f, 0.0f);
  const ImVec4 base = theme::col(theme::mix(fill, IM_COL32_WHITE, 0.14f * h));
  ImGui::PushStyleColor(ImGuiCol_Button, base);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, base);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::col(theme::mix(fill, IM_COL32_BLACK, 0.18f)));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::col(theme::mix(fill, IM_COL32_WHITE, 0.2f)));
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
  const bool r = ImGui::Button(label.c_str(), size);
  ImGui::PopStyleColor(5);
  return r;
}

bool text_tabs(const char* id, const std::vector<TextTab>& tabs, int* sel) {
  ImGui::PushID(id);
  const float fs = ImGui::GetFontSize();
  const float h = std::round(fs * 2.0f);
  const float gap = fs * 0.45f;  // from a word to its number
  const float room = ImGui::GetContentRegionAvail().x;
  const ImVec2 start = ImGui::GetCursorScreenPos();
  auto* dl = ImGui::GetWindowDrawList();
  // Where there is little room the words stand nearer to each other, then in more rows, and at last a word is cut.
  constexpr float kNear = 0.25f;
  constexpr float kFar = 0.6f;
  struct Words {
    std::string text, count, note;
    float text_w = 0, w = 0;
  };
  std::vector<Words> words;
  float all = 0;
  for (const auto& t : tabs) {
    Words one{t.text, t.count > 0 ? std::to_string(t.count) : std::string(), t.note, 0, 0};
    float after = 0;
    for (const auto* s : {&one.note, &one.count}) after += s->empty() ? 0.0f : ImGui::CalcTextSize(s->c_str()).x + gap;
    one.text = ellipsize(one.text, std::max(fs, room - after - fs * kNear * 2));
    one.text_w = ImGui::CalcTextSize(one.text.c_str()).x;
    one.w = one.text_w + after;
    all += one.w;
    words.push_back(std::move(one));
  }
  const float pad = words.empty() ? 0.0f : std::clamp((room - all) / (2.0f * static_cast<float>(words.size())), fs * kNear, fs * kFar);
  bool changed = false;
  ImVec2 at = start;
  float right = start.x;
  ImVec2 under(start.x, start.x);  // the chosen word, left and right
  float under_y = 0;
  for (std::size_t i = 0; i < words.size(); ++i) {
    const auto& t = words[i];
    const float w = t.w + pad * 2;
    if (at.x > start.x && at.x + w > start.x + room + 0.5f) at = ImVec2(start.x, at.y + h);
    ImGui::SetCursorScreenPos(at);
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::InvisibleButton("tab", ImVec2(w, h)) && *sel != static_cast<int>(i)) {
      *sel = static_cast<int>(i);
      changed = true;
    }
    const bool on = *sel == static_cast<int>(i);
    const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered() || on, 0.12f);
    ImGui::PopID();
    ImVec2 tp(at.x + pad, at.y + (h - fs) * 0.5f);
    if (on) {
      under = ImVec2(tp.x, tp.x + t.w);
      under_y = at.y - start.y;
    }
    dl->AddText(tp, ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kText, hot))), t.text.c_str());
    tp.x += t.text_w + gap;
    if (!t.note.empty()) {
      dl->AddText(tp, ImGui::GetColorU32(theme::col(theme::kTextFaint)), t.note.c_str());
      tp.x += ImGui::CalcTextSize(t.note.c_str()).x + gap;
    }
    if (!t.count.empty()) dl->AddText(tp, ImGui::GetColorU32(theme::col(theme::kYellow)), t.count.c_str());
    at.x += w;
    right = std::max(right, at.x);
  }
  const float l = anim::to(ImGui::GetID("l"), under.x - start.x, 0.18f);
  const float r = anim::to(ImGui::GetID("r"), under.y - start.x, 0.18f);
  const float y = start.y + under_y + h;
  dl->AddRectFilled(ImVec2(start.x + l, y - 2), ImVec2(start.x + r, y), ImGui::GetColorU32(theme::col(theme::kAccentSoft)), 1.0f);
  ImGui::SetCursorScreenPos(start);
  ImGui::Dummy(ImVec2(right - start.x, at.y + h - start.y));
  ImGui::PopID();
  return changed;
}

void tab_line(ImDrawList* dl, const ImGuiTabBar& bar, ImGuiID id, bool ground) {
  const auto t = std::ranges::find(bar.Tabs, bar.VisibleTabId, &ImGuiTabItem::ID);
  if (t == bar.Tabs.end() || t->Width <= 0) return;
  // The tabs between the leading and the trailing ones are scrolled.
  const bool scrolled = (t->Flags & ImGuiTabItemFlags_SectionMask_) == 0;
  const float at = t->Offset - (scrolled ? bar.ScrollingAnim : 0.0f);
  const float l = bar.BarRect.Min.x + anim::to(id, at, 0.18f), r = bar.BarRect.Min.x + anim::to(id + 1, at + t->Width, 0.18f);
  const float top = bar.BarRect.Min.y, bottom = bar.BarRect.Max.y;
  dl->PushClipRect(ImVec2(scrolled ? bar.ScrollingRectMinX : bar.BarRect.Min.x, top), ImVec2(scrolled ? bar.ScrollingRectMaxX : bar.BarRect.Max.x, bottom));
  if (ground) dl->AddRectFilled(ImVec2(l, top + 1), ImVec2(r, bottom - 1), theme::with_alpha(theme::kAccentSoft, 0.14f), ImGui::GetStyle().TabRounding, ImDrawFlags_RoundCornersTop);
  dl->AddRectFilled(ImVec2(l + 8, bottom - 2), ImVec2(r - 8, bottom), theme::kAccentSoft, 1.0f);
  dl->PopClipRect();
}

void menu_under(bool right) {
  const ImVec2 a = ImGui::GetItemRectMin();
  const ImVec2 b = ImGui::GetItemRectMax();
  ImGui::SetNextWindowPos(ImVec2(right ? b.x : a.x, b.y + 4), ImGuiCond_Appearing, ImVec2(right ? 1.0f : 0.0f, 0.0f));
}

bool empty_state(Icon icon_id, const char* text, const char* button) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const ImVec2 room = ImGui::GetContentRegionAvail();
  const float is = std::round(fs * 1.9f);
  const float bh = button != nullptr ? ImGui::GetFrameHeight() + fs * 0.9f : 0.0f;
  const float h = is + fs * 1.6f + bh;
  const float x = o.x + room.x * 0.5f;
  float y = o.y + std::max(0.0f, std::round((room.y - h) * 0.45f));
  auto* dl = ImGui::GetWindowDrawList();
  ImFont* big = theme::icon_font_huge();
  const float iw = big->CalcTextSizeA(is, FLT_MAX, 0.0f, icon(icon_id)).x;
  dl->AddText(big, is, ImVec2(std::round(x - iw * 0.5f), y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), icon(icon_id));
  y += is + fs * 0.6f;
  const std::string shown = ellipsize(text, room.x);
  dl->AddText(ImVec2(std::round(x - ImGui::CalcTextSize(shown.c_str()).x * 0.5f), y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), shown.c_str());
  y += fs;
  bool pressed = false;
  if (button != nullptr) {
    const float bw = ImGui::CalcTextSize(button).x + ImGui::GetStyle().FramePadding.x * 2 + fs;
    ImGui::SetCursorScreenPos(ImVec2(std::round(x - bw * 0.5f), y + fs * 0.9f));
    pressed = ImGui::Button(button, ImVec2(bw, 0));
  } else {
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 1));
  }
  return pressed;
}

bool search_box(const char* id, std::string* text, const char* hint, float width, bool focus, bool large) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const ImVec2 pad(std::round(fs * (large ? 2.5f : 2.1f)), std::round(fs * (large ? 0.8f : 0.45f)));
  const ImVec2 b(a.x + width, a.y + fs + pad.y * 2);
  auto* dl = ImGui::GetWindowDrawList();
  const float on = anim::on(ImGui::GetID((std::string(id) + "_on").c_str()), ImGui::GetActiveID() == ImGui::GetID(id), 0.18f);
  glow(dl, a, b, 8.0f, theme::kAccentSoft, on * 0.5f, 7.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
  ImGui::PushStyleColor(ImGuiCol_Border, theme::col(theme::mix(theme::kBorderStrong, theme::kAccentSoft, on)));
  ImGui::SetNextItemWidth(width);
  if (focus) ImGui::SetKeyboardFocusHere();
  bool changed = ImGui::InputTextWithHint(id, hint, text, ImGuiInputTextFlags_EscapeClearsAll);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  const ImU32 ic = ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kAccentSoft, on)));
  dl->AddText(ImVec2(a.x + fs * (large ? 0.9f : 0.6f), a.y + pad.y), ic, icon(Icon::Search));
  return changed;
}

bool round_button(const char* id, Icon icon_id, float d, ImU32 fill, ImU32 color, const char* tooltip) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(d, d));
  const float h = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
  const float press = anim::on(ImHashStr("held", 0, ImGui::GetItemID()), ImGui::IsItemActive(), 0.08f);
  auto* dl = ImGui::GetWindowDrawList();
  const ImVec2 c(p.x + d * 0.5f, p.y + d * 0.5f);
  ImVec4 bg = fill != 0 ? theme::col(theme::mix(fill, theme::kLift, 0.14f * h)) : theme::col(theme::kLift, 0.09f * h);
  dl->AddCircleFilled(c, d * 0.5f * (1.0f - 0.06f * press), ImGui::GetColorU32(bg), 32);
  const float fs = ImGui::GetFontSize();
  const ImVec2 ts = ImGui::CalcTextSize(icon(icon_id));
  if (icon_id == Icon::Stop) {  // solid: "stop what runs"
    const float k = std::round(fs * 0.34f);
    dl->AddRectFilled(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), ImGui::GetColorU32(theme::col(color)), 2.5f);
  } else {
    dl->AddText(ImVec2(std::round(c.x - ts.x * 0.5f), std::round(c.y - fs * 0.5f)), ImGui::GetColorU32(theme::col(color)), icon(icon_id));
  }
  if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tooltip);
  return clicked;
}

void glow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 color, float strength, float reach) {
  if (strength <= 0.01f) return;
  constexpr int kRings = 7;
  const float step = reach / static_cast<float>(kRings);
  for (int i = 0; i < kRings; ++i) {
    const float d = step * (static_cast<float>(i) + 0.5f);
    const float f = 1.0f - static_cast<float>(i) / static_cast<float>(kRings);
    dl->AddRect(ImVec2(a.x - d, a.y - d), ImVec2(b.x + d, b.y + d), theme::with_alpha(color, 0.20f * f * f * strength), rounding + d, 0, step + 0.5f);
  }
}

void dot_grid(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 offset, float step, float alpha) {
  if (step < 6.0f || alpha <= 0.01f) return;
  const float r = std::clamp(step * 0.036f, 0.7f, 1.6f);
  const ImU32 col = theme::with_alpha(theme::kBorderStrong, 0.75f * alpha);
  float x0 = a.x + std::fmod(offset.x, step);
  float y0 = a.y + std::fmod(offset.y, step);
  if (x0 < a.x) x0 += step;
  if (y0 < a.y) y0 += step;
  for (float y = y0; y < b.y; y += step) {
    for (float x = x0; x < b.x; x += step) dl->AddRectFilled(ImVec2(x - r, y - r), ImVec2(x + r, y + r), col);
  }
}

void row_highlight(ImDrawList* dl, ImGuiID id, ImVec2 a, ImVec2 b, bool hovered, bool selected) {
  const float h = anim::on(ImHashStr("row", 0, id), hovered, 0.10f);
  const float s = anim::on(ImHashStr("sel", 0, id), selected, 0.16f);
  if (h > 0.01f) dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::with_alpha(theme::kHover, h * 0.9f))), 5.0f);
  if (s > 0.01f) dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::with_alpha(theme::kSelected, s))), 5.0f);
}

void chevron(ImDrawList* dl, ImVec2 c, float size, float open, ImU32 color) {
  const float a = open * IM_PI * 0.5f;
  const float cs = std::cos(a), sn = std::sin(a);
  const float k = size * 0.30f;
  auto turn = [&](float x, float y) { return ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs); };
  const ImVec2 pts[3] = {turn(-k * 0.55f, -k), turn(k * 0.55f, 0), turn(-k * 0.55f, k)};
  dl->AddPolyline(pts, 3, color, 0, std::max(1.2f, size * 0.11f));
}

void status_pill(const char* text, ImVec4 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(icon(Icon::Dot));
  ImGui::PopStyleColor();
  ImGui::SameLine(0, 2);
  ImGui::TextUnformatted(text);
}

void diff_text(const std::string& text) {
  ImGui::PushFont(theme::mono_font());
  for (const auto& line : base::split(text, '\n', false)) {
    ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    if (line.starts_with("+++") || line.starts_with("---")) {
      c = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    } else if (line.starts_with("+")) {
      c = theme::col(theme::kGreen);
    } else if (line.starts_with("-")) {
      c = theme::col(theme::kRed);
    } else if (line.starts_with("~")) {
      c = theme::col(theme::kAccentSoft);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, c);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(line.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
  }
  ImGui::PopFont();
}

void ksl_text(const std::string& text) {
  ImGui::PushFont(theme::mono_font());
  const ImVec4 comment = theme::col(theme::kTextMuted);
  const ImVec4 record = theme::col(theme::kPurple);
  const ImVec4 directive = theme::col(theme::kAccentSoft);
  for (const auto& line : base::split(text, '\n', false)) {
    if (line.empty()) {
      ImGui::NewLine();
      continue;
    }
    if (line[0] == '#') {
      ImGui::TextColored(comment, "%s", line.c_str());
      continue;
    }
    auto sp = line.find(' ');
    std::string head = line.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : line.substr(sp);
    ImGui::TextColored(head[0] == '@' ? record : directive, "%s", head.c_str());
    if (!rest.empty()) {
      ImGui::SameLine(0, 0);
      ImGui::TextUnformatted(rest.c_str());
    }
  }
  ImGui::PopFont();
}

void muted(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextV(fmt, args);
  ImGui::PopStyleColor();
  va_end(args);
}

namespace {

bool splitter(const char* id, bool vertical, float* size, float min_a, float min_b, float total, float length) {
  constexpr float kThick = 6.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(id, vertical ? ImVec2(kThick, std::max(1.0f, length)) : ImVec2(std::max(1.0f, length), kThick));
  bool hot = ImGui::IsItemHovered();
  bool active = ImGui::IsItemActive();
  if (hot || active) ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
  if (hot && !active) ImGui::SetItemTooltip("%s", tr("Drag to resize"));
  auto* dl = ImGui::GetWindowDrawList();
  ImU32 c = active ? ImGui::GetColorU32(theme::accent(0.9f)) : hot ? ImGui::GetColorU32(theme::accent(0.5f)) : theme::with_alpha(theme::kLift, 0.07f);
  if (vertical) {
    float x = p.x + kThick * 0.5f;
    dl->AddLine(ImVec2(x, p.y), ImVec2(x, p.y + length), c, active || hot ? 2.0f : 1.0f);
  } else {
    float y = p.y + kThick * 0.5f;
    dl->AddLine(ImVec2(p.x, y), ImVec2(p.x + length, y), c, active || hot ? 2.0f : 1.0f);
  }
  if (!active) {
    *size = std::clamp(*size, min_a, std::max(min_a, total - min_b));
    return false;
  }
  float d = vertical ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y;
  *size = std::clamp(*size + d, min_a, std::max(min_a, total - min_b));
  return d != 0.0f;
}

}  // namespace

bool vsplitter(const char* id, float* size, float min_a, float min_b, float total, float height) {
  return splitter(id, true, size, min_a, min_b, total, height);
}

bool hsplitter(const char* id, float* size, float min_a, float min_b, float total, float width) {
  return splitter(id, false, size, min_a, min_b, total, width);
}

void hand_on_hover() {
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
}

void update_cursor(bool skip) {
  ImGuiContext& g = *GImGui;
  if (skip || g.MouseCursor != ImGuiMouseCursor_Arrow || g.HoveredId == 0 || g.ActiveId != 0) return;
  if (g.HoveredIdIsDisabled) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    return;
  }
  // Window chrome (title bar, scrollbars, dock tabs) keeps the arrow.
  if (g.HoveredWindow != nullptr && (g.HoveredId == g.HoveredWindow->MoveId || g.HoveredId == ImGui::GetWindowScrollbarID(g.HoveredWindow, ImGuiAxis_X) ||
                                     g.HoveredId == ImGui::GetWindowScrollbarID(g.HoveredWindow, ImGuiAxis_Y))) {
    return;
  }
  ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
}

void ksl_wrapped(const std::string& text) {
  ImGui::PushFont(theme::mono_font());
  const ImVec4 comment = theme::col(theme::kTextMuted);
  const ImVec4 record = theme::col(theme::kPurple);
  const ImVec4 directive = theme::col(theme::kAccentSoft);
  const ImVec4 level = theme::col(theme::kOrange);
  ImGui::PushTextWrapPos(0.0f);
  for (const auto& line : base::split(text, '\n', false)) {
    if (line.empty()) {
      ImGui::Spacing();
      continue;
    }
    if (line.starts_with("--- ")) {
      ImGui::Spacing();
      ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kTextMuted));
      ImGui::TextUnformatted(line.substr(4).c_str());
      ImGui::PopStyleColor();
      ImGui::Separator();
      continue;
    }
    if (line[0] == '#') {
      ImGui::PushStyleColor(ImGuiCol_Text, comment);
      ImGui::TextWrapped("%s", line.c_str());
      ImGui::PopStyleColor();
      continue;
    }
    // The head: the directive with its padding (KSL aligns values at column 8), or "L2 worker"
    // of a trail line; the rest wraps aligned after it.
    std::size_t end = line.find(' ');
    bool is_level = line.size() > 1 && line[0] == 'L' && line[1] >= '0' && line[1] <= '9';
    if (is_level && end != std::string::npos) end = line.find(' ', line.find_first_not_of(' ', end));
    if (end == std::string::npos) end = line.size();
    std::size_t rest_at = line.find_first_not_of(' ', end);
    if (rest_at == std::string::npos) rest_at = line.size();
    std::string head = line.substr(0, rest_at);
    std::string rest = line.substr(rest_at);
    ImGui::TextColored(head[0] == '@' ? record : is_level ? level : directive, "%s", head.c_str());
    if (!rest.empty()) {
      ImGui::SameLine(0, 0);
      ImGui::TextWrapped("%s", rest.c_str());
    }
  }
  ImGui::PopTextWrapPos();
  ImGui::PopFont();
}

bool copy_button(const char* id, const std::string& text) {
  static std::map<ImGuiID, double> copied;  // button → time of the last copy
  const ImGuiID key = ImGui::GetID(id);
  auto it = copied.find(key);
  bool recent = it != copied.end() && ImGui::GetTime() - it->second < 1.5;
  bool r = icon_button(id, recent ? Icon::Check : Icon::Copy, recent ? tr("Copied") : tr("Copy"));
  if (r) {
    ImGui::SetClipboardText(text.c_str());
    copied[key] = ImGui::GetTime();
  }
  return r;
}

std::string ellipsize(const std::string& s, float width) {
  if (ImGui::CalcTextSize(s.c_str()).x <= width) return s;
  const std::string ell = "…";
  if (ImGui::CalcTextSize(ell.c_str()).x > width) return {};
  std::size_t lo = 0;
  std::size_t hi = s.size();
  while (lo < hi) {
    std::size_t mid = (lo + hi + 1) / 2;
    while (mid > 0 && (static_cast<unsigned char>(s[mid]) & 0xC0) == 0x80) --mid;
    if (mid <= lo) break;
    if (ImGui::CalcTextSize((s.substr(0, mid) + ell).c_str()).x <= width) {
      lo = mid;
    } else {
      hi = mid - 1;
      while (hi > lo && (static_cast<unsigned char>(s[hi]) & 0xC0) == 0x80) --hi;
    }
  }
  return s.substr(0, lo) + ell;
}

std::string ellipsize_path(const std::string& s, float width) {
  if (ImGui::CalcTextSize(s.c_str()).x <= width) return s;
  // Whole folders go first; a last name too long on its own loses its end.
  for (std::size_t at = s.find_first_of("/\\", 1); at != std::string::npos; at = s.find_first_of("/\\", at + 1)) {
    std::string tail = "…" + s.substr(at);
    if (ImGui::CalcTextSize(tail.c_str()).x <= width) return tail;
  }
  const auto last = s.find_last_of("/\\");
  return ellipsize(last == std::string::npos ? s : s.substr(last + 1), width);
}

void same_line_if_fits(float width, float spacing) {
  const float gap = spacing < 0 ? ImGui::GetStyle().ItemSpacing.x : spacing;
  if (ImGui::GetItemRectMax().x + gap + width <= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine(0, gap);
}

namespace {

bool g_follows_content = false;  // the dialog of the last dialog_size() has the height of what is in it

// The height a window needs to show all that was in it the frame before.
float height_of_content(const ImGuiWindow& w) {
  return w.ContentSizeIdeal.y + w.WindowPadding.y * 2 + w.DecoOuterSizeY1 + w.DecoOuterSizeY2 + w.DecoInnerSizeY1;
}

// A person pulls an edge or a corner of it.
bool pulled(ImGuiWindow* w) {
  const ImGuiID id = ImGui::GetActiveID();
  if (id == 0) return false;
  for (int i = 0; i < 4; ++i) {
    if (id == ImGui::GetWindowResizeCornerID(w, i) || id == ImGui::GetWindowResizeBorderID(w, static_cast<ImGuiDir>(i))) return true;
  }
  return false;
}

}  // namespace

void dialog_size(ImVec2 want_em, ImVec2 least_em) {
  g_follows_content = want_em.y <= 0;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float fs = ImGui::GetFontSize();
  const ImVec2 most(vp->WorkSize.x * kDialogShare, vp->WorkSize.y * kDialogShare);
  const ImVec2 least(std::min(least_em.x * fs, most.x), std::min(least_em.y * fs, most.y));
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing,
                          ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(fit_dialog(ImVec2(want_em.x * fs, want_em.y * fs), vp->WorkSize), ImGuiCond_Appearing);
  ImGui::SetNextWindowSizeConstraints(least, most);
}

void dialog_keep_inside() {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  // ImGui fits a window to its content once, as it appears: a list that is measured a frame later, or text that comes when a file was read, was
  // cut off. The height follows until the person gives it one.
  if (std::exchange(g_follows_content, false) && (w->Flags & ImGuiWindowFlags_AlwaysAutoResize) == 0) {
    const ImGuiID own = ImGui::GetID("##own_height"), last = ImGui::GetID("##last_height");
    auto* kept = ImGui::GetStateStorage();
    if (w->Appearing) kept->SetBool(own, false);
    const bool pulls = pulled(w);
    if (pulls && std::abs(w->SizeFull.y - kept->GetFloat(last, w->SizeFull.y)) >= 1.0f) kept->SetBool(own, true);  // not one who only made it wider
    if (!pulls) kept->SetFloat(last, w->SizeFull.y);
    if (!w->Appearing && !pulls && !kept->GetBool(own)) {
      const ImGuiViewport* vp = ImGui::GetMainViewport();
      const float h = std::floor(std::min(height_of_content(*w), vp->WorkSize.y * kDialogShare));
      if (std::abs(h - w->SizeFull.y) >= 1.0f) {
        ImGui::SetWindowPos(ImVec2(w->Pos.x, std::floor(w->Pos.y + (w->SizeFull.y - h) * 0.5f)));  // its middle stays where it is
        ImGui::SetWindowSize(ImVec2(w->SizeFull.x, h));
        kept->SetFloat(last, h);
      }
    }
  }
  // Not while it appears: its size is not known yet, and ImGui centers it once it is.
  if (w->Appearing || w->HiddenFramesCannotSkipItems > 0 || w->HiddenFramesCanSkipItems > 0 || ImGui::GetFrameCount() - w->LastFrameJustFocused < 3) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 p = ImGui::GetWindowPos();
  const ImVec2 to = keep_on(p, ImGui::GetWindowSize(), vp->WorkPos, vp->WorkSize);
  if (to.x != p.x || to.y != p.y) ImGui::SetWindowPos(to);
}

void same_line_right(float width) {
  const float used = ImGui::GetItemRectMax().x - ImGui::GetCursorScreenPos().x + ImGui::GetCursorPosX();
  if (const float at = ImGui::GetContentRegionMax().x - width; at >= used + 12) ImGui::SameLine(at);
}

void name_value(const std::string& name, const std::string& value) {
  const float left = ImGui::GetCursorScreenPos().x;
  const float room = ImGui::GetContentRegionAvail().x;
  const float value_w = ImGui::CalcTextSize(value.c_str()).x;
  const std::string shown = ellipsize(name, std::max(0.0f, room - value_w - ImGui::GetFontSize() * 0.8f));
  ImGui::TextUnformatted(shown.c_str());
  if (shown != name && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", name.c_str());
  ImGui::SameLine(0, 0);  // a place given to SameLine counts from the window here and from the cell in a table
  ImGui::SetCursorScreenPos(ImVec2(left + std::max(0.0f, room - value_w), ImGui::GetCursorScreenPos().y));
  ImGui::TextUnformatted(value.c_str());
}

void prop(const char* key, const std::string& value) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::TextDisabled("%s", key);
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s", value.c_str());
}

void status_dot(const std::string& status, bool active, double pulse) {
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float r = ImGui::GetTextLineHeight() * 0.30f;
  ImVec4 c = active ? theme::col(theme::kYellow, static_cast<float>(0.6 + 0.4 * std::sin(pulse * 5.0))) : status_color(status);
  dl->AddCircleFilled(ImVec2(p.x + r + 1, p.y + ImGui::GetTextLineHeight() * 0.5f), r, ImGui::GetColorU32(c));
  ImGui::Dummy(ImVec2(r * 2 + 4, ImGui::GetTextLineHeight()));
  ImGui::SameLine();
}

std::string counted(const char* name, std::size_t n, const char* id) { return (n > 0 ? fmt::format("{} ({})", name, n) : std::string(name)) + id; }

}  // namespace kk::gui::ui
