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
#include "widgets.hpp"

namespace kk::gui {

std::vector<std::span<const unsigned char>> gui_guides();  // docs/gui.md, docs/gui.ru.md (CMakeLists.txt)

namespace {

// A name at the left, its control at the right; under each other when there is no room.
void setting(const char* name) {
  const float left = ImGui::GetFontSize() * 13;
  ImGui::AlignTextToFramePadding();
  ui::muted("%s", name);
  if (ImGui::GetWindowWidth() > ImGui::GetFontSize() * 28) ImGui::SameLine(left);
}

}  // namespace

bool appearance_page(GuiSettings& s) {
  bool changed = false;
  const float w = ImGui::GetFontSize() * 14;
  setting(tr("Language"));
  ImGui::SetNextItemWidth(w);
  if (ImGui::BeginCombo("##lang", lang_name(s.lang))) {
    for (auto l : {Lang::En, Lang::Ru}) {
      if (ImGui::Selectable(lang_name(l), s.lang == l)) {
        s.lang = l;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  ImGui::Spacing();
  setting(tr("Interface text size"));
  ImGui::SetNextItemWidth(w);
  ImGui::SliderFloat("##ui_scale", &s.ui_scale, 0.8f, 1.6f, "%.2f");
  changed |= ImGui::IsItemDeactivatedAfterEdit();  // the slider does not move under the mouse while it is dragged
  ImGui::Spacing();
  setting(tr("Smooth animations"));
  changed |= ImGui::Checkbox("##anim", &s.animations);
  return changed;
}

bool schema_page(GuiSettings& s) {
  bool changed = false;
  setting(tr("Default block size"));
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
  changed |= ImGui::SliderFloat("##block_scale", &s.block_scale, kMinBlockScale, kMaxBlockScale, "%.2f");
  ImGui::Spacing();
  auto choice = [&](const char* id, const char* name, bool* by_block, const char* other) {
    ImGui::PushID(id);
    setting(name);
    if (ImGui::RadioButton(tr("by block"), *by_block)) changed = *by_block = true;
    ImGui::SameLine(0, 16);
    if (ImGui::RadioButton(other, !*by_block)) {
      *by_block = false;
      changed = true;
    }
    ImGui::PopID();
    ImGui::Spacing();
  };
  choice("blocks", tr("Block colors"), &s.blocks_by_block, tr("by status"));
  choice("links", tr("Link colors"), &s.links_by_block, tr("by link kind"));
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
