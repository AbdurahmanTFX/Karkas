#include "settings_pages.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "i18n.hpp"
#include "kk/core/markdown.hpp"
#include "kk/core/platform.hpp"
#include "markdown_view.hpp"
#include "settings_ui.hpp"
#include "theme.hpp"
#include "widgets.hpp"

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

bool schema_page(GuiSettings& s, float width) {
  bool changed = false;
  const std::array<const char*, 2> blocks = {tr("by block"), tr("by status")};
  const std::array<const char*, 2> links = {tr("by block"), tr("by link kind")};
  ui::group_begin("", width);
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
  static const std::array<std::vector<core::md::Block>, 2> docs = [] {
    std::array<std::vector<core::md::Block>, 2> d;
    const auto files = gui_guides();
    for (std::size_t i = 0; i < d.size() && i < files.size(); ++i) {
      d[i] = core::md::parse(std::string_view(reinterpret_cast<const char*>(files[i].data()), files[i].size()));
      // The title and the words for a reader of the file are not for the window: from the first section on.
      const auto first = std::find_if(d[i].begin(), d[i].end(), [](const core::md::Block& b) { return b.kind == core::md::Kind::Heading && b.level == 2; });
      d[i].erase(d[i].begin(), first);
    }
    return d;
  }();
  const auto& doc = docs[lang() == Lang::Ru ? 1 : 0];
  const auto out = [](const std::string&, bool) { return kMdOut; };
  if (auto click = markdown_view("guide", doc, out, std::numeric_limits<std::size_t>::max(), width); click && click->href.starts_with("https://")) {
    (void)core::open_with_desktop(click->href);
  }
}

}  // namespace kk::gui
