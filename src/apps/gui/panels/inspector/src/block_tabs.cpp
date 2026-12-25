// The tabs of a block in the inspector (docs/adr/0102): its files; the block itself, that is what it guarantees, its ports and
// its history; the conditions one works on it under; its card is card_editor.
#include <fmt/format.h>
#include <imgui.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "file_rows.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/inspector.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/model.hpp"

namespace kk::gui {

namespace {

// Names whole, up to half of the width; what is cut is in the tooltip.
void ports_table(const std::vector<const analysis::PortRow*>& ports) {
  const float half = ImGui::GetContentRegionAvail().x * 0.5f - ImGui::GetFontSize() * 1.6f;
  auto cut = [](const std::string& text, float width, ImU32 color) {
    const std::string shown = ui::ellipsize(text, width);
    ImGui::TextColored(theme::col(color), "%s", shown.c_str());
    return shown != text && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort);
  };
  if (!ImGui::BeginTable("ports", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) return;
  ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("signature", ImGuiTableColumnFlags_WidthStretch);
  for (const auto* p : ports) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const ImU32 color = p->dir == "in" ? theme::kTeal : p->dir == "out" ? theme::kTextMuted : theme::kPurple;
    ImGui::TextColored(theme::col(color), "%s", icon(p->dir == "fn" ? Icon::Play : Icon::Dot));
    ImGui::SameLine(0, 4);
    if (cut(p->name, half, theme::kText)) ImGui::SetTooltip("%s", p->name.c_str());
    ImGui::TableNextColumn();
    ImGui::PushFont(theme::mono_font());
    const bool tip = cut(p->signature, ImGui::GetContentRegionAvail().x, theme::kTextMuted);
    ImGui::PopFont();
    if (tip) ImGui::SetTooltip("%s", p->signature.c_str());
  }
  ImGui::EndTable();
}

// How many of its parts wait for somebody to look at them: their code changed since.
int waiting(const guarantees::Sheet& f) {
  if (!f.leaf) return static_cast<int>(f.stale.size());
  int n = 0;
  for (const auto& p : f.parts) n += p.behind ? 1 : 0;
  return n;
}

}  // namespace

void Inspector::files_tab(const Model& m, const analysis::BlockRow& b) {
  auto row = [&](const std::string& path, const std::string& name) {
    const std::string shown = ui::ellipsize_path(name, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2.0f);
    const std::string label = with_icon(name.ends_with(".ksl") ? Icon::Card : Icon::Code, shown);
    if (ImGui::Selectable((label + "##" + path).c_str(), s_.req.open_file == path)) s_.open_file(path);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", path.c_str());
  };
  row(b.dir + "/block.ksl", "block.ksl");
  if (b.kind == "group") {
    ImGui::Spacing();
    ui::muted("%s", tr("The code is in the blocks inside"));
    for (const auto& id : m.snap->children_of(b.id)) {
      const auto* x = m.snap->block(id);
      if (x == nullptr) continue;
      const std::string label = with_icon(kind_icon(x->kind), ui::ellipsize(project::last_segment(id), ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2.0f));
      if (ImGui::Selectable((label + "##" + id).c_str())) s_.go_to(m, id);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", x->purpose.c_str());
    }
    return;
  }
  if (m.req.selected != b.id) return;  // the list of the block chosen before
  for (const auto& folder : by_folder(m.files, b.dir)) {
    if (!folder.name.empty()) {
      ImGui::Spacing();
      ui::muted("%s", with_icon(Icon::Folder, ui::ellipsize_path(folder.name, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2.0f)).c_str());
    }
    for (const auto& f : folder.files) row(f.path, f.name);
  }
}

void Inspector::block_tab(const Model& m, const analysis::BlockRow& b) {
  promises(m, b);
  if (const auto ports = m.snap->ports_of(b.id); !ports.empty() && ui::section(ui::counted(tr("PORTS"), ports.size(), "###ports").c_str())) ports_table(ports);
  const auto it = m.snap->history.find(b.id);
  if (it == m.snap->history.end() || !ui::section(ui::counted(tr("HISTORY"), it->second.size(), "###hist").c_str(), false)) return;
  for (const auto& [ticket, text] : it->second) {
    ImGui::TextColored(theme::col(theme::kAccentSoft), "%s", ticket.c_str());
    ImGui::SameLine();
    ImGui::TextWrapped("%s", text.c_str());
  }
}

// What it guarantees: in the words of its card, and as formal promises of its parts (docs/adr/0095). A group has only the second.
void Inspector::promises(const Model& m, const analysis::BlockRow& b) {
  const auto it = m.snap->invariants.find(b.id);
  const std::size_t n = it != m.snap->invariants.end() ? it->second.size() : 0;
  // They belong to leaves and shared blocks (3.8): shown (and editable) for them even when none is written yet.
  const bool in_words = n > 0 || b.kind == "leaf" || b.kind == "shared";
  if (!ui::section((std::string(tr("INVARIANTS")) + "###inv").c_str())) return;
  const auto* f = m.formulas && m.formulas->scope == b.id ? m.formulas.get() : nullptr;
  std::vector<ui::TextTab> kinds;
  if (in_words) kinds.push_back({.text = tr("In words"), .note = n > 0 ? std::to_string(n) : std::string()});
  kinds.push_back({.text = tr("Formal promises"),
                   .count = f != nullptr ? waiting(*f) : 0,
                   .note = f != nullptr && f->all > 0 ? fmt::format("{}/{}", f->marked, f->all) : std::string()});
  int only = 0;
  int* chosen = in_words ? &promises_ : &only;
  (void)ui::text_tabs("promises", kinds, chosen);
  ImGui::Spacing();
  if (in_words && *chosen == 0) guarantees(m, b);
  else formulas(m, b.id);
}

void Inspector::conditions_tab(const Model& m, const analysis::BlockRow& b) {
  if (!s_.only_looks()) {
    team_block(m, b.id);
    if (ui::section(ui::counted(tr("REMARKS AND REQUESTS"), marks_.remarks(b.id), "###remarks").c_str())) remarks_of(b.id);
  }
  s_.req.agent_view = ui::section((std::string(tr("WHAT THE AGENTS SEE")) + "###view").c_str(), false);
  if (s_.req.agent_view) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
    ImGui::BeginChild("viewtext", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PushFont(theme::mono_font());
    ImGui::TextUnformatted(m.view_text.c_str());
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleColor();
  }
  if (!s_.only_looks() && ui::section(ui::counted(tr("PINNED"), marks_.pins(b.id), "###pins").c_str())) pins_of(b.id, b.dir, b.kind == "group");
}

}  // namespace kk::gui
