#include "kk/gui/toolbar.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/canvas.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/sketch_layer.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/tier_combo.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

void Toolbar::draw(const Model& m) {
  // One row: where we are at the left, what can be done at the right. The tools go to a row of their own when
  // the panel is narrow.
  const float x0 = ImGui::GetCursorScreenPos().x;
  const float avail = ImGui::GetContentRegionAvail().x - 8;
  const float crumbs = std::min(address_.width(m), avail * 0.6f);
  const float gap = ImGui::GetFontSize();
  const bool beside = width_ + crumbs + gap <= avail;
  address_.draw(m, beside ? avail - width_ - gap : avail);
  if (beside) ImGui::SameLine(0, 0);
  if (beside) ImGui::SetCursorScreenPos(ImVec2(x0 + avail - width_, ImGui::GetCursorScreenPos().y));
  ui::tool_row_begin();
  if (s_.notes) {
    notes_tools(m);
  } else {
    tools(m);
  }
  width_ = ui::tool_row_end();
  if (!s_.notes) layer_.draw_bar(m);
}

void Toolbar::tools(const Model& m) {
  const bool locked = s_.locked();
  auto line = [] {
    ImGui::SameLine(0, 6);
    ui::tool_fit(8);
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine(0, 6);
  };
  ImGui::BeginDisabled(locked || m.box(m.req.scope) != nullptr);  // in uncut code there is no place for a block
  if (ui::icon_button("tb_add", Icon::Plus, s_.designing() ? tr("Add a block to the sketch") : tr("Add a block"))) design_.add_block_here();
  ImGui::SameLine(0, 4);
  bool proto = s_.design;  // ghost blocks and dependencies for the architect (ADR 0035)
  if (ui::toggle("tb_proto", Icon::Sketch, tr("Design mode"), &proto)) design_.set(proto);
  ImGui::EndDisabled();
  ImGui::SameLine(0, 4);
  canvas_.arrange_buttons(m);
  line();
  bool all = s_.req.all_levels;
  if (ui::toggle("tb_all", Icon::Layers, tr("All levels"), &all)) canvas_.set_all_levels(m, all);
  ImGui::SameLine(0, 4);
  view_button();
  line();
  // Design mode: Undo takes back the last change of the sketch, not one of the schema.
  ImGui::BeginDisabled(s_.designing() ? !design_.can_undo() : (!m.can_undo || locked));
  if (ui::icon_button("tb_undo", Icon::Undo, s_.designing() ? tr("Undo the last change of the sketch") : tr("Undo the last edit"))) {
    if (s_.designing()) {
      design_.undo();
    } else {
      s_.worker.undo();
    }
  }
  ImGui::EndDisabled();
  ImGui::SameLine(0, 4);
  if (ui::icon_button("tb_fit", Icon::Fit, tr("Fit to view"))) s_.ask.fit_frames = 1;
  ImGui::SameLine(0, 4);
  lock_button();
  if (s_.tool) return;  // the AI is the user's own, nothing to choose
  line();
  model_chip(m);
}

void Toolbar::view_items() {
  if (!s_.notes) {
    ImGui::MenuItem(with_icon(Icon::Link, tr("Links to shared blocks")).c_str(), nullptr, &s_.req.show_use);
    ImGui::MenuItem(with_icon(Icon::Eye, tr("Only direct links")).c_str(), nullptr, &s_.shown.direct_only);
  }
  if (ImGui::MenuItem(with_icon(Icon::Corner, tr("Lines with right angles")).c_str(), nullptr, s_.settings.square_lines)) canvas_.square_lines(!s_.settings.square_lines);
  bool changed = ImGui::MenuItem(with_icon(Icon::Cube, tr("Blocks by status")).c_str(), nullptr, !s_.settings.blocks_by_block);
  if (changed) s_.settings.blocks_by_block = !s_.settings.blocks_by_block;
  if (ImGui::MenuItem(with_icon(Icon::Link, tr("Links by kind")).c_str(), nullptr, !s_.settings.links_by_block)) {
    s_.settings.links_by_block = !s_.settings.links_by_block;
    changed = true;
  }
  if (changed) s_.settings_changed();
}

void Toolbar::view_button() {
  if (ui::icon_button("tb_view", Icon::Sliders, tr("View"))) ImGui::OpenPopup("view_popup");
  ui::menu_under();
  if (ImGui::BeginPopup("view_popup")) {
    ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);  // several of them at once
    view_items();
    ImGui::PopItemFlag();
    ImGui::Separator();
    if (ImGui::MenuItem(with_icon(Icon::Focus, tr("Schema only")).c_str(), nullptr, s_.shown.schema_only.has_value())) s_.set_schema_only(!s_.shown.schema_only);
    ImGui::EndPopup();
  }
}

void Toolbar::lock_button() {
  if (s_.only_looks()) return;
  bool locked = s_.locked();
  if (ui::icon_button("tb_lock", locked ? Icon::Lock : Icon::Unlock, locked ? tr("Unlock the schema") : tr("Lock the schema"), locked)) {
    locked = !locked;
    canvas_.set_locked(locked);
  }
}

// --- Schema toolbar chip: pick AI & method (API / MCP) for this level or selected block ---------

void Toolbar::model_chip(const Model& m) {
  int level = project::block_level(s_.req.scope) + 1;
  bool sel = !s_.req.selected.empty() && m.snap->block(s_.req.selected) != nullptr;
  auto short_tier = [&](const std::string& tier) -> std::string {
    const auto* t = ai_.cfg().tier(tier);
    if (t == nullptr) return tier;
    return fmt::format("{} ({})", tier, (ai_.cfg().mcp() || t->is_mcp()) ? "MCP" : "API");
  };
  std::string cur;
  if (sel) {
    auto p = ai_.cfg().pin(s_.req.selected);
    cur = fmt::format(fmt::runtime(tr("AI: {}")), p.tier.empty() ? std::string(tr("auto")) : short_tier(p.tier));
  } else {
    auto it = ai_.cfg().levels.find(level);
    cur = fmt::format(fmt::runtime(tr("AI: {}")), it == ai_.cfg().levels.end() ? std::string(tr("auto")) : short_tier(it->second));
  }
  if (ui::icon_button("tb_model", Icon::Agent, ui::tip(cur.c_str(), tr("Which AI works here")).c_str())) {
    ImGui::OpenPopup("model_popup");
  }
  ui::menu_under(true);
  if (!ImGui::BeginPopup("model_popup")) return;
  ImGui::PushItemWidth(ImGui::GetFontSize() * 24);
  ui::panel_title(tr("Who works here"));
  ImGui::Spacing();
  if (ai_.cfg().models.empty()) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 24);
    ui::muted("%s", tr("No AI connected yet"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
  }
  ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("Level {}: every block at this depth")), level).c_str());
  auto lit = ai_.cfg().levels.find(level);
  std::string pick;
  if (tier_combo(ai_, "##lvl", lit == ai_.cfg().levels.end() ? "" : lit->second, tr("by role (default)"), &pick)) {
    ai_.set_pin("levels", std::to_string(level), pick);
  }
  if (sel) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("Block {} and everything inside it")), s_.req.selected).c_str());
    auto bit = ai_.cfg().block_tiers.find(s_.req.selected);
    if (tier_combo(ai_, "##blk", bit == ai_.cfg().block_tiers.end() ? "" : bit->second, tr("as its level"), &pick)) {
      ai_.set_pin("blocks", s_.req.selected, pick);
    }
    ui::muted("%s", fmt::format(fmt::runtime(tr("now: {}")), ai_.effective_model(m, s_.req.selected)).c_str());
  }
  ImGui::Spacing();
  ImGui::Separator();
  if (ImGui::Selectable(with_icon(Icon::Gear, tr("AI settings...")).c_str())) ai_.open_pages();
  ImGui::PopItemWidth();
  ImGui::EndPopup();
}

// --- toolbar and dialogs ------------------------------------------------------------------------------

void Toolbar::notes_tools(const Model& m) {
  const bool locked = s_.locked();
  auto line = [] {
    ImGui::SameLine(0, 6);
    ui::tool_fit(8);
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine(0, 6);
  };
  auto make = [&](const char* dialog) {
    s_.note_dialog.open = dialog;
    s_.note_dialog.target = s_.req.scope;
    s_.note_dialog.title.clear();
    s_.note_dialog.focus = true;
  };
  ImGui::BeginDisabled(locked);
  if (ui::icon_button("tb_note", Icon::FilePlus, tr("New note"))) make("add_note");
  ImGui::SameLine(0, 4);
  if (ui::icon_button("tb_topic", Icon::Folder, tr("New topic"))) make("add_topic");
  ImGui::EndDisabled();
  ImGui::SameLine(0, 4);
  canvas_.arrange_buttons(m);
  line();
  bool all = s_.req.all_levels;
  if (ui::toggle("tb_all", Icon::Layers, tr("All levels"), &all)) canvas_.set_all_levels(m, all);
  ImGui::SameLine(0, 4);
  view_button();
  line();
  ImGui::BeginDisabled(!m.can_undo || locked);
  if (ui::icon_button("tb_undo", Icon::Undo, tr("Undo the last edit"))) s_.worker.undo();
  ImGui::EndDisabled();
  ImGui::SameLine(0, 4);
  if (ui::icon_button("tb_fit", Icon::Fit, tr("Fit to view"))) s_.ask.fit_frames = 1;
  ImGui::SameLine(0, 4);
  lock_button();
}

}  // namespace kk::gui
