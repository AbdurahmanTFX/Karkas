#include "kk/gui/settings_pages.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/gui/anim.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/keys.hpp"
#include "kk/base/markdown.hpp"
#include "kk/base/platform.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/settings_ui.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui {

std::vector<std::span<const unsigned char>> gui_guides();  // docs/gui.md, docs/gui.ru.md (CMakeLists.txt)

bool appearance_page(GuiSettings& s, float width) {
  bool changed = false;
  const float w = ImGui::GetFontSize() * 14;
  ui::group_begin("", width);
  ImGui::SetNextItemWidth(ui::row({.name = tr("Language"), .control = w}));
  if (ImGui::BeginCombo("##lang", lang_name(s.lang))) {
    for (auto l : {Lang::En, Lang::Ru}) {
      if (ImGui::Selectable(lang_name(l), s.lang == l)) {
        s.lang = l;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  ImGui::SetNextItemWidth(ui::row({.name = tr("Interface text size"), .control = w}));
  float percent = s.ui_scale * 100;
  if (ImGui::SliderFloat("##ui_scale", &percent, 80, 160, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) s.ui_scale = percent / 100;
  changed |= ImGui::IsItemDeactivatedAfterEdit();  // the slider does not move under the mouse while it is dragged
  ui::row({.name = tr("Smooth animations"), .control = ui::switch_width()});
  changed |= ui::switch_button("##anim", &s.animations);
  ui::group_end();
  const std::array<const char*, 2> day = {icon(Icon::Moon), icon(Icon::Sun)};
  const std::array<const char*, 2> day_tips = {tr("Dark theme"), tr("Light theme")};
  ui::group_title(tr("Themes"), width, ui::segmented_width(day));
  int at = s.light ? 1 : 0;
  bool other = ui::segmented("light", day, &at, day_tips);
  s.light = at == 1;
  ui::group_begin("", width);
  const float room = ui::row_free_begin();
  other |= ui::palette_cards("palettes", room, &s.palette);
  if (other) theme::use(s.palette, s.light);
  changed |= other;
  ui::row_free_end();
  ui::group_end();
  return changed;
}

namespace {

// Which keys are being chosen, and what came of the last choice.
struct Choosing {
  std::optional<keys::Action> now, said;
  std::string note;
  bool bad = false;
};
Choosing g_choosing;

// The keys of one action as a button. True when it was clicked.
bool keys_button(const char* id, const std::string& text, float w, bool choosing) {
  const float em = ImGui::GetFontSize();
  const float h = ImGui::GetFrameHeight();
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const ImVec2 b(a.x + w, a.y + h);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
  ui::hand_on_hover();
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
  const float on = anim::on(ImGui::GetID((std::string(id) + "_on").c_str()), choosing, 0.16f);
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kInputBg, theme::kHover, hot * 0.6f))), 6.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::mix(theme::kBorder, theme::kBorderStrong, hot), theme::kAccentSoft, on))), 6.0f);
  const std::string shown = choosing ? std::string(tr("Press the keys")) : text.empty() ? std::string("\xE2\x80\x94") : text;
  const ImU32 c = choosing ? theme::kAccentSoft : text.empty() ? theme::kTextFaint : theme::kText;
  dl->AddText(ImVec2(std::round(a.x + (w - ImGui::CalcTextSize(shown.c_str()).x) * 0.5f), a.y + std::round((h - em) * 0.5f)), ImGui::GetColorU32(theme::col(c)), shown.c_str());
  return clicked;
}

}  // namespace

bool keys_page(GuiSettings& s) {
  using keys::Action;
  bool changed = false;
  const float em = ImGui::GetFontSize();
  const float side = ui::icon_button_width(Icon::Close, nullptr);
  const float w = std::round(em * 11);
  auto& ch = g_choosing;
  if (ch.now && !keys::listening()) ch = {};  // the page was left in the middle of it
  if (ch.now) {
    keys::listen();
    if (const ImGuiKeyChord c = keys::pressed_now(); c == ImGuiKey_Escape) {
      ch = {};
    } else if (c != 0) {
      ch.said = std::exchange(ch.now, std::nullopt);
      ch.bad = keys::reserved(c);
      if (ch.bad) {
        ch.note = fmt::format(fmt::runtime(tr("{} is taken by the program itself")), keys::text(c));
      } else {
        const auto lost = keys::set(*ch.said, c);
        ch.note = lost ? fmt::format(fmt::runtime(tr("Taken from: {}")), tr(keys::info(*lost).name)) : std::string();
        changed = true;
      }
    }
  }
  bool on_choice = false;  // the mouse is on what belongs to the choice
  const char* heads[] = {tr("Program"), tr("Schema"), tr("Panels"), tr("Run")};
  for (int g = 0; g < static_cast<int>(keys::Group::Count); ++g) {
    ui::group_begin(heads[g]);
    for (const auto& k : keys::all()) {
      if (static_cast<int>(k.group) != g) continue;
      const bool now = ch.now == k.action;
      const bool said = ch.said == k.action && !ch.note.empty();
      ui::row({.name = tr(k.name), .note = said ? ch.note : std::string(), .control = w + side + 4, .icon = k.icon, .note_color = ch.bad ? theme::kRed : theme::kOrange});
      ImGui::PushID(k.id);
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const ImGuiKeyChord has = keys::of(k.action);
      // Beside the keys: take them away while they are chosen, else back to the first ones.
      if (now ? has != 0 : has != k.first) {
        if (ui::icon_button("side", now ? Icon::Close : Icon::Undo, now ? tr("No keys") : tr("As at first"))) {
          const auto lost = keys::set(k.action, now ? 0 : k.first);
          ch = {.now = std::nullopt, .said = k.action, .note = lost ? fmt::format(fmt::runtime(tr("Taken from: {}")), tr(keys::info(*lost).name)) : std::string()};
          changed = true;
        }
        if (now) on_choice |= ImGui::IsItemHovered();
      }
      ImGui::SetCursorScreenPos(ImVec2(at.x + side + 4, at.y));
      if (keys_button("keys", keys::text(has), w, now)) {
        ch = {};
        if (!now) ch.now = k.action, keys::listen();
        on_choice = true;
      }
      if (now) on_choice |= ImGui::IsItemHovered();
      ImGui::PopID();
    }
    ui::group_end();
  }
  if (ch.now && !on_choice && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ch = {};
  if (!keys::changes().empty() && ui::icon_button("all", Icon::Undo, nullptr, false, tr("All keys as at first"))) {
    keys::load({});
    ch = {};
    changed = true;
  }
  if (changed) s.keys = keys::changes();
  return changed;
}

bool schema_page(GuiSettings& s) {
  bool changed = false;
  const std::array<const char*, 2> blocks = {tr("by block"), tr("by status")};
  const std::array<const char*, 2> links = {tr("by block"), tr("by link kind")};
  ui::group_begin("");
  int at = s.blocks_by_block ? 0 : 1;
  ui::row({.name = tr("Block colors"), .control = ui::segmented_width(blocks)});
  if (ui::segmented("blocks", blocks, &at)) s.blocks_by_block = at == 0, changed = true;
  at = s.links_by_block ? 0 : 1;
  ui::row({.name = tr("Link colors"), .control = ui::segmented_width(links)});
  if (ui::segmented("links", links, &at)) s.links_by_block = at == 0, changed = true;
  ui::row({.name = tr("Lines with right angles"), .control = ui::switch_width()});
  changed |= ui::switch_button("##square", &s.square_lines);
  ImGui::SetNextItemWidth(ui::row({.name = tr("Block size"), .control = ImGui::GetFontSize() * 14}));
  float percent = s.block_scale * 100;
  if (ImGui::SliderFloat("##block_scale", &percent, kMinBlockScale * 100, kMaxBlockScale * 100, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) {
    s.block_scale = percent / 100;
    changed = true;
  }
  ui::group_end();
  return changed;
}

void guide_page(float width) {
  static const std::array<std::vector<base::md::Block>, 2> docs = [] {
    std::array<std::vector<base::md::Block>, 2> d;
    const auto files = gui_guides();
    for (std::size_t i = 0; i < d.size() && i < files.size(); ++i) {
      d[i] = base::md::parse(std::string_view(reinterpret_cast<const char*>(files[i].data()), files[i].size()));
      // The title and the words for a reader of the file are not for the window: from the first section on.
      const auto first = std::find_if(d[i].begin(), d[i].end(), [](const base::md::Block& b) { return b.kind == base::md::Kind::Heading && b.level == 2; });
      d[i].erase(d[i].begin(), first);
    }
    return d;
  }();
  const auto& doc = docs[lang() == Lang::Ru ? 1 : 0];
  const auto out = [](const std::string&, bool) { return kMdOut; };
  if (auto click = markdown_view("guide", doc, out, std::numeric_limits<std::size_t>::max(), width); click && click->href.starts_with("https://")) {
    (void)base::open_with_desktop(click->href);
  }
}

}  // namespace kk::gui
