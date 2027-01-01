#include "kk/gui/choice.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <iterator>

#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui::ui {

namespace {

// A row is title + " ###" + id: without the space "C#" would end at its own sign.

// Latin and Cyrillic letters; the others stay.
std::string lowered(std::string_view text) {
  std::string out = base::to_lower(text);
  for (std::size_t i = 0; i + 1 < out.size(); ++i) {
    const auto lead = static_cast<unsigned char>(out[i]), next = static_cast<unsigned char>(out[i + 1]);
    if (lead != 0xD0) continue;
    if (next >= 0x90 && next <= 0x9F) {  // А to П
      out[i + 1] = static_cast<char>(next + 0x20);
    } else if (next >= 0xA0 && next <= 0xAF) {  // Р to Я
      out[i] = static_cast<char>(0xD1);
      out[i + 1] = static_cast<char>(next - 0x20);
    } else if (next == 0x81) {  // Ё
      out[i] = static_cast<char>(0xD1);
      out[i + 1] = static_cast<char>(0x91);
    }
    ++i;
  }
  return out;
}

// What is chosen of many: a field that looks them up, under it those that fit. In the popup that is open; true when something was chosen.
bool search_choice(const char* any, std::string* value, const Options& options) {
  static std::string typed;  // only one such list is open at a time
  const float fs = ImGui::GetFontSize(), line = ImGui::GetTextLineHeightWithSpacing();
  float width = std::max(fs * 12, ImGui::CalcTextSize(any).x);
  for (const auto& [_, title] : options) width = std::max(width, ImGui::CalcTextSize(title.c_str()).x);
  width += fs * 3;  // the tick of the chosen one, the scroll bar
  if (ImGui::IsWindowAppearing()) {
    typed.clear();
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(width);
  const bool enter = ImGui::InputTextWithHint("##find", with_icon(Icon::Search, tr("Search")).c_str(), &typed, ImGuiInputTextFlags_EnterReturnsTrue);
  const auto found = matching(options, typed);
  const bool all = base::trim(typed).empty();
  bool chosen = false;
  if (enter && !all && !found.empty()) {
    *value = found.front().first;
    chosen = true;
  }
  const auto rows = std::clamp<std::size_t>(found.size() + (all ? 1 : 0), 1, 12);
  ImGui::BeginChild("##options", ImVec2(width, line * static_cast<float>(rows) + fs * 0.5f));
  if (all && ImGui::MenuItem(any, nullptr, value->empty())) {
    value->clear();
    chosen = true;
  }
  for (const auto& [id, title] : found) {
    if (!ImGui::MenuItem((title + " ###" + id).c_str(), nullptr, *value == id)) continue;
    *value = id;
    chosen = true;
  }
  if (found.empty()) ui::muted("%s", tr("Nothing found"));
  ImGui::EndChild();
  return chosen;
}

// The button of a list: `text` in it, accented when something is chosen. Its list opens under it.
bool begin_list(const char* id, const std::string& said, bool on) {
  const float fs = ImGui::GetFontSize(), pad = std::round(fs * 0.55f), mark = std::round(fs * 1.1f);
  const std::string text = ui::ellipsize(said, std::max(fs * 3, ImGui::GetContentRegionMax().x - pad * 2 - mark));
  const ImVec2 size(ImGui::CalcTextSize(text.c_str()).x + pad * 2 + mark, ImGui::GetFrameHeight());
  ui::same_line_if_fits(size.x, 6);
  const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
  if (ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav)) ImGui::OpenPopup(id);
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered() || ImGui::IsPopupOpen(id), 0.12f);
  ui::hand_on_hover();
  const ImU32 color = ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::mix(theme::kTextMuted, theme::kText, hot)));
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kLift, (on ? 0.13f : 0.03f) + 0.05f * hot)), 6.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kBorderStrong, on ? 0.45f : 0.8f)), 6.0f);
  dl->AddText(ImVec2(a.x + pad, a.y + (size.y - fs) * 0.5f), color, text.c_str());
  ui::chevron(dl, ImVec2(b.x - pad - mark * 0.25f, (a.y + b.y) * 0.5f), fs * 0.7f, 1.0f, color);
  ImGui::SetNextWindowPos(ImVec2(a.x, b.y + 4), ImGuiCond_Appearing);
  if (!ImGui::BeginPopup(id)) return false;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();  // at once, a field with the focus takes the key for itself
  return true;
}

}  // namespace

Options matching(const Options& options, const std::string& typed) {
  const auto wanted = lowered(base::trim(typed));
  Options out;
  std::ranges::copy_if(options, std::back_inserter(out), [&](const auto& o) { return base::contains(lowered(o.second), wanted) || base::contains(lowered(o.first), wanted); });
  return out;
}

bool choice(const char* id, const std::string& name, const char* any, std::string* value, const Options& options) {
  const auto it = std::ranges::find(options, *value, &std::pair<std::string, std::string>::first);
  const bool on = it != options.end();
  if (!begin_list(id, on ? it->second : name, on)) return false;
  bool picked = false;
  if (any != nullptr) {
    picked = search_choice(any, value, options);
    if (picked) ImGui::CloseCurrentPopup();
  } else {
    for (const auto& [x, title] : options) {
      if (!ImGui::MenuItem((title + " ###" + x).c_str(), nullptr, *value == x)) continue;
      *value = x;
      picked = true;
    }
  }
  ImGui::EndPopup();
  return picked;
}

bool choices(const char* id, const std::string& name, std::vector<std::string>* values, const Options& options) {
  static std::string typed;
  std::string said;
  for (const auto& v : *values) {
    const auto it = std::ranges::find(options, v, &std::pair<std::string, std::string>::first);
    if (it != options.end()) said += (said.empty() ? "" : ", ") + it->second;
  }
  if (!begin_list(id, said.empty() ? name : said, !said.empty())) return false;
  const float fs = ImGui::GetFontSize(), line = ImGui::GetTextLineHeightWithSpacing();
  float width = fs * 12;
  for (const auto& [_, title] : options) width = std::max(width, ImGui::CalcTextSize(title.c_str()).x);
  width += fs * 3;
  if (ImGui::IsWindowAppearing()) {
    typed.clear();
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(width);
  ImGui::InputTextWithHint("##find", with_icon(Icon::Search, tr("Search")).c_str(), &typed);
  const auto found = matching(options, typed);
  bool changed = false;
  ImGui::BeginChild("##options", ImVec2(width, line * static_cast<float>(std::clamp<std::size_t>(found.size(), 1, 12)) + fs * 0.5f));
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);  // several of them at once
  for (const auto& [value, title] : found) {
    const auto at = std::ranges::find(*values, value);
    if (!ImGui::MenuItem((title + " ###" + value).c_str(), nullptr, at != values->end())) continue;
    if (at == values->end()) values->push_back(value);
    else values->erase(at);
    changed = true;
  }
  ImGui::PopItemFlag();
  if (found.empty()) ui::muted("%s", tr("Nothing found"));
  ImGui::EndChild();
  ImGui::EndPopup();
  return changed;
}

}  // namespace kk::gui::ui
