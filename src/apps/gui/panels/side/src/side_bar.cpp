#include "kk/gui/side_bar.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/notes_agent.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/library_panel.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/proposals.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"

namespace kk::gui {

// --- activity bar ----------------------------------------------------------------------------

void SideBar::draw_activity_bar(const Model* m) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  float w = std::round(ImGui::GetFontSize() * 3.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kActivityBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 4));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2));
  ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::BeginViewportSideBar("##activity", vp, ImGuiDir_Left, w, fl)) {
    auto* dl = ImGui::GetWindowDrawList();
    const bool talk = s_.conversation(m);  // the chat is the whole window
    const bool bare = s_.bare(m);          // there is no block to explore
    auto place = [&](Icon ic, const char* tip, int badge, bool on) {
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImVec2 size(w, w * 0.92f);
      ImGui::InvisibleButton(tip, size);
      bool hot = ImGui::IsItemHovered();
      const bool clicked = ImGui::IsItemClicked();
      if (hot) ImGui::SetTooltip("%s", tip);
      if (on) dl->AddRectFilled(p, ImVec2(p.x + 2, p.y + size.y), theme::kAccent);
      ImFont* f = theme::icon_font_big();
      float fs = f->FontSize;
      dl->AddText(f, fs, ImVec2(p.x + (size.x - fs) * 0.5f, p.y + (size.y - fs) * 0.5f),
                  on || hot ? theme::kText : theme::kTextMuted, icon(ic));
      if (badge > 0) {
        std::string n = badge > 99 ? "99+" : std::to_string(badge);
        float r = ImGui::GetFontSize() * 0.48f;
        ImVec2 c(p.x + size.x * 0.70f, p.y + size.y * 0.70f);
        dl->AddCircleFilled(c, r, theme::kAccent);
        ImVec2 ts = ImGui::CalcTextSize(n.c_str());
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.8f, ImVec2(c.x - ts.x * 0.4f, c.y - ts.y * 0.4f), IM_COL32_WHITE, n.c_str());
      }
      return clicked;
    };
    const auto view = [&](SideView v, Icon ic, const char* tip, int badge) {
      const bool on = s_.shown.side == v && s_.settings.show_side && !(bare && v == SideView::Explorer);
      if (place(ic, tip, badge, on)) s_.side_view(v);
    };
    int pending = 0;
    if (m != nullptr) {
      for (const auto& c : m->changes) pending += c.status.value == "pending" ? 1 : 0;
      for (const auto& p : m->proposals) pending += p.status == "pending" ? 1 : 0;  // notes (ADR 0039)
    }
    view(SideView::Explorer, Icon::Files, tr("Explorer"), 0);
    view(SideView::Search, Icon::Search, tr("Search"), 0);
    if (!s_.only_looks()) view(SideView::Changes, Icon::Changes, s_.notes ? tr("AI proposals") : tr("Schema changes"), pending);
    if (!s_.notes && !s_.only_looks()) view(SideView::Library, Icon::Library, tr("Library"), 0);
    // The others are no views of the side bar: a panel and a window of their own.
    if (!s_.only_looks() && place(Icon::Chat, s_.notes ? tr("Notes assistant") : tr("Chat"), 0, s_.shown.chat || talk)) {
      s_.shown.chat = !s_.shown.chat || talk;
      s_.ask.chat_box = s_.shown.chat;
    }
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - w - 4);
    if (place(Icon::Gear, tr("Settings"), 0, s_.shown.settings && !project_page(s_.shown.page))) s_.toggle_settings();
  }
  ImGui::End();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor();
}

// --- side bar ----------------------------------------------------------------------------------

void SideBar::draw(const Model* m) {
  s_.lit.tree_hover.clear();
  if (!s_.settings.show_side) return;
  std::array<const char*, 4> titles = {"Explorer", "Search", "Schema changes", "Library"};
  if (s_.notes) titles[2] = "AI proposals";  // the notes assistant's (ADR 0039)
  const auto view = static_cast<std::size_t>(s_.shown.side);
  bool open = true;
  const bool visible = tiles_.begin(Tile::Side, tr(titles[view]), &open, theme::kSideBg, ImVec2(10, 8));
  const bool library = s_.shown.side == SideView::Library;
  const bool headed = visible && tiles_.alone();
  if (headed) {
    if (tiles_.header(Tile::Side, tr(titles[view]), library ? [this] { library_.draw_update(); } : std::function<void()>())) open = false;
    ImGui::Spacing();
  }
  if (!open) {
    s_.settings.show_side = false;  // the activity bar and the header show it again
    s_.settings_changed();
  }
  if (!visible) {
    ImGui::End();
    return;
  }
  if (m == nullptr) {
    // Empty until the project is read: the cube in the middle says it is on its way.
  } else if (s_.shown.side == SideView::Explorer) {
    explorer(*m);
  } else if (s_.shown.side == SideView::Search) {
    search(*m);
  } else if (library) {
    library_.draw_list(*m, !headed);
  } else if (s_.notes) {
    proposals(*m);
  } else {
    changes(*m);
  }
  ImGui::End();
}

void SideBar::explorer(const Model& m) {
  const auto& snap = *m.snap;
  const float em = ImGui::GetFontSize();
  ui::search_box("##filter", &filter_, tr("Filter"), ImGui::GetContentRegionAvail().x, false, false);
  ImGui::Spacing();
  if (snap.blocks.empty()) {
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", s_.notes ? tr("No notes yet") : tr("No blocks yet"));
    ImGui::PopTextWrapPos();
    return;
  }
  const std::string f = base::to_lower(filter_);
  std::map<std::string, bool> memo;
  std::function<bool(const std::string&)> visible = [&](const std::string& id) -> bool {
    if (f.empty()) return true;
    if (auto it = memo.find(id); it != memo.end()) return it->second;
    const auto* b = snap.block(id);
    bool v = b != nullptr && (base::contains(base::to_lower(id), f) || base::contains(base::to_lower(b->purpose), f));
    if (b != nullptr && !v) {
      for (const auto& c : b->children) v = v || visible(c);
    }
    return memo[id] = v;
  };
  ImGui::BeginChild("tree", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  auto* dl = ImGui::GetWindowDrawList();
  ImGuiStorage* st = ImGui::GetStateStorage();
  const bool moved = std::exchange(tree_scope_, s_.req.scope) != s_.req.scope;  // the way to the level shown opens once
  const float rh = std::round(em * 1.9f);
  const float step = std::round(em * 1.15f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 1));
  std::function<void(const std::string&, int)> node = [&](const std::string& id, int depth) {
    if (!visible(id)) return;
    const auto* b = snap.block(id);
    if (b == nullptr) return;
    const bool group = b->kind == "group";
    ImGui::PushID(id.c_str());
    bool* kept = st->GetBoolRef(ImGui::GetID("open"), false);
    if (group && moved && (s_.req.scope == id || s_.req.scope.starts_with(id + "."))) *kept = true;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const ImVec2 b2(a.x + std::max(em, ImGui::GetContentRegionAvail().x), a.y + rh);
    const float x = a.x + em * 0.2f + static_cast<float>(depth) * step;
    const bool pressed = ImGui::InvisibleButton("row", ImVec2(b2.x - a.x, rh));
    const ImGuiID row = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered();
    const bool on_chevron = group && ImGui::GetIO().MousePos.x < x + em * 1.1f;
    if (pressed && on_chevron) {
      *kept = !*kept;
    } else if (pressed && ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift) {
      s_.pick(id);  // as on the schema (docs/adr/0072)
    } else if (pressed) {
      s_.select(id);
    }
    if (group && ImGui::IsItemFocused()) {
      if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) *kept = true;
      if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) *kept = false;
    }
    if (hovered && !on_chevron && ImGui::IsMouseDoubleClicked(0)) {
      s_.go_to(m, id);
      if (s_.notes && !group) book_.open(m, id);  // a note opens its text
    }
    if (hovered) {
      s_.lit.tree_hover = id;
      if (!b->purpose.empty() && !s_.notes && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", b->purpose.c_str());
    }
    if (ImGui::BeginPopupContextItem("ctx")) {
      if (ImGui::MenuItem(with_icon(Icon::Schema, tr("Show on the schema")).c_str())) s_.go_to(m, id);
      if (ImGui::MenuItem(with_icon(Icon::CheckCircle, tr("Add to the selection")).c_str(), nullptr, false, !s_.is_picked(id))) s_.pick(id);
      if (group && ImGui::MenuItem(with_icon(Icon::Layers, tr("Open")).c_str())) s_.enter(id);
      if (group && !s_.notes && id != s_.seen.block && ImGui::MenuItem(with_icon(Icon::Windows, tr("Open as a project")).c_str())) s_.open_alone(id);
      if (ImGui::MenuItem(with_icon(Icon::Card, tr("Open card in editor")).c_str())) s_.open_file(b->dir + "/block.ksl");
      if (ImGui::MenuItem(with_icon(Icon::Folder, tr("Open folder")).c_str())) s_.worker.open_block_folder(id);
      if (!s_.notes && !s_.only_looks() && ImGui::MenuItem(with_icon(Icon::Archive, tr("Export to zip...")).c_str())) s_.ask.zip = id;
      ImGui::EndPopup();
    }
    const bool open = group && (*kept || !f.empty());
    if (ImGui::IsRectVisible(a, b2)) {
      const bool picked = s_.is_picked(id);
      ui::row_highlight(dl, row, a, b2, hovered, picked || s_.req.selected == id);
      for (int d = 0; d < depth; ++d) {  // the groups it is in
        const float gx = std::round(a.x + em * 0.2f + static_cast<float>(d) * step + em * 0.55f);
        dl->AddLine(ImVec2(gx, a.y), ImVec2(gx, b2.y + 1), ImGui::GetColorU32(theme::col(theme::kBorder)));
      }
      const float mid = (a.y + b2.y) * 0.5f;
      if (group) {
        ui::chevron(dl, ImVec2(x + em * 0.55f, mid), em * 0.7f, anim::on(ImGui::GetID("turn"), open, 0.14f), ImGui::GetColorU32(theme::col(theme::kTextMuted)));
      }
      const float ty = std::round(mid - em * 0.5f);
      const ImVec4 ic = group ? kFolderColor : b->kind == "entry" ? kEntryColor : b->kind == "shared" ? kSharedColor : s_.color_of(m, id);
      const float ix = x + em * 1.25f;
      dl->AddText(ImVec2(ix, ty), ImGui::GetColorU32(ic), icon(s_.notes && !group ? Icon::File : kind_icon(b->kind, open)));
      const float tx = ix + em * 1.45f;
      const bool here = s_.req.scope == id;  // the level on the schema
      dl->AddText(ImVec2(tx, ty), ImGui::GetColorU32(theme::col(here ? theme::kAccentSoft : theme::kText)),
                  ui::ellipsize(book_.title(m, id), b2.x - tx - em * (picked ? 2.4f : 1.2f)).c_str());
      if (picked) dl->AddText(ImVec2(b2.x - em * 2.1f, ty), ImGui::GetColorU32(theme::col(theme::kAccentSoft)), icon(Icon::Check));
      if (!s_.notes) {  // notes have no status
        const bool active = s_.lit.active.contains(id);
        const ImVec4 sc = active ? theme::col(theme::kYellow, static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0))) : status_color(b->status);
        dl->AddCircleFilled(ImVec2(b2.x - em * 0.6f, mid), em * 0.2f, ImGui::GetColorU32(sc));
      }
    }
    ImGui::PopID();
    if (open) {
      for (const auto& c : b->children) node(c, depth + 1);
    }
  };
  if (s_.seen.block.empty()) {
    for (const auto& id : snap.top_level) node(id, 0);
  } else {
    node(s_.seen.block, 0);
  }
  ImGui::PopStyleVar();
  ImGui::EndChild();
}

void SideBar::search(const Model& m) {
  const auto& snap = *m.snap;
  ImGui::SetNextItemWidth(-1);
  if (s_.ask.search_box) {
    ImGui::SetKeyboardFocusHere();
    s_.ask.search_box = false;
  }
  if (s_.notes) {
    // Notes (ADR 0038): titles and texts; each found note with the line where the words are.
    std::string hint = with_icon(Icon::Search, tr("Search notes: titles and texts"));
    ImGui::InputTextWithHint("##search", hint.c_str(), search_, sizeof search_);
    std::string q = project::fold_title(base::trim(search_));
    if (q.empty()) return;
    struct Found {
      std::string id, line;
    };
    std::vector<Found> found;
    for (const auto& b : snap.blocks) {
      std::string line;
      bool hit = base::contains(project::fold_title(b.purpose), q);
      if (const auto* n = book_.of(m, b.id)) {
        for (const auto& l : base::split(n->text, '\n')) {
          if (base::contains(project::fold_title(l), q)) {
            line = std::string(base::trim(l));
            hit = true;
            break;
          }
        }
      }
      if (hit) found.push_back({b.id, line});
      if (found.size() >= 300) break;
    }
    ImGui::Spacing();
    ui::muted("%s", fmt::format(fmt::runtime(tr("found: {}")), found.size()).c_str());
    for (const auto& f : found) {
      const auto* b = snap.block(f.id);
      ImGui::PushID(f.id.c_str());
      if (ImGui::Selectable("##r", s_.req.selected == f.id, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, ImGui::GetTextLineHeight() * 2.1f))) {
        s_.go_to(m, f.id);
        if (ImGui::IsMouseDoubleClicked(0) && b != nullptr && b->kind != "group") book_.open(m, f.id);
      }
      ImVec2 mn = ImGui::GetItemRectMin();
      float w = ImGui::GetItemRectSize().x;
      auto* dl = ImGui::GetWindowDrawList();
      bool topic = b != nullptr && b->kind == "group";
      dl->AddText(ImVec2(mn.x + 2, mn.y), ImGui::GetColorU32(topic ? kFolderColor : theme::col(theme::kAccentSoft)), icon(topic ? Icon::Folder : Icon::File));
      float tx = mn.x + ImGui::CalcTextSize(icon(Icon::Folder)).x + 8;
      dl->AddText(ImVec2(tx, mn.y), ImGui::GetColorU32(ImGuiCol_Text), ui::ellipsize(book_.title(m, f.id), w - (tx - mn.x)).c_str());
      dl->AddText(ImVec2(tx, mn.y + ImGui::GetTextLineHeight()), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                  ui::ellipsize(f.line.empty() ? f.id : f.line, w - (tx - mn.x)).c_str());
      ImGui::PopID();
    }
    return;
  }
  std::string hint = with_icon(Icon::Search, tr("Search blocks, purposes, ports"));
  ImGui::InputTextWithHint("##search", hint.c_str(), search_, sizeof search_);
  std::string q = base::to_lower(base::trim(search_));
  if (q.empty()) return;
  std::vector<const analysis::BlockRow*> blocks;
  for (const auto& b : snap.blocks) {
    if (!s_.within(b.id)) continue;
    if (base::contains(base::to_lower(b.id), q) || base::contains(base::to_lower(b.purpose), q)) blocks.push_back(&b);
    if (blocks.size() >= 200) break;
  }
  std::vector<const analysis::PortRow*> ports;
  for (const auto& p : snap.ports) {
    if (!s_.within(p.block)) continue;
    if (base::contains(base::to_lower(p.name), q) || base::contains(base::to_lower(p.signature), q)) ports.push_back(&p);
    if (ports.size() >= 200) break;
  }
  ImGui::Spacing();
  if (ui::section(ui::counted(tr("BLOCKS"), blocks.size(), "###sb").c_str())) {
    for (const auto* b : blocks) {
      ImGui::PushID(b->id.c_str());
      if (ImGui::Selectable("##r", s_.req.selected == b->id, 0, ImVec2(0, ImGui::GetTextLineHeight() * 2.1f))) s_.go_to(m, b->id);
      ImVec2 mn = ImGui::GetItemRectMin();
      auto* dl = ImGui::GetWindowDrawList();
      ImVec4 ic = b->kind == "group" ? kFolderColor : s_.color_of(m, b->id);
      dl->AddText(ImVec2(mn.x + 2, mn.y), ImGui::GetColorU32(ic), icon(kind_icon(b->kind)));
      float tx = mn.x + ImGui::CalcTextSize(icon(Icon::Folder)).x + 8;
      dl->AddText(ImVec2(tx, mn.y), ImGui::GetColorU32(ImGuiCol_Text), b->id.c_str());
      dl->AddText(ImVec2(tx, mn.y + ImGui::GetTextLineHeight()), ImGui::GetColorU32(ImGuiCol_TextDisabled), b->purpose.c_str());
      ImGui::PopID();
    }
  }
  if (ui::section(ui::counted(tr("PORTS"), ports.size(), "###sp").c_str())) {
    for (const auto* p : ports) {
      std::string label = fmt::format("{}  {}:{}", icon(p->dir == "fn" ? Icon::Play : Icon::Dot), p->block, p->name);
      if (ImGui::Selectable((label + "##" + p->block + p->name).c_str())) s_.go_to(m, p->block);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s %s", p->dir.c_str(), p->signature.c_str());
    }
  }
}

namespace {

// The lines of a change's diff as it is written and edited: "+ text".
std::string diff_lines(const project::Change& c) {
  std::string out;
  for (const auto& d : c.diff) out += std::string(1, d.op) + " " + d.text + "\n";
  return out;
}

}  // namespace

void SideBar::changes(const Model& m) {
  if (m.changes.empty()) {
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", tr("No changes yet"));
    ImGui::PopTextWrapPos();
    return;
  }
  const auto rows = changes_head(m);
  const project::Change* sel = nullptr;
  for (const auto* c : rows) {
    if (c->id == s_.req.change) sel = c;
  }
  float avail_h = ImGui::GetContentRegionAvail().y;
  float avail_w = ImGui::GetContentRegionAvail().x;
  float& list_h = s_.settings.changes_list_h;
  if (list_h <= 0) list_h = avail_h * 0.35f;
  list_h = std::clamp(list_h, 70.0f, std::max(70.0f, avail_h - 140.0f));
  // The list scrolls on its own (wheel), the details below it too.
  ImGui::BeginChild("clist", ImVec2(0, sel != nullptr ? list_h : 0));
  for (const auto* c : rows) change_row(*c);
  ImGui::EndChild();
  if (sel == nullptr) return;
  ui::hsplitter("csplit", &list_h, 70.0f, 140.0f, avail_h, avail_w);
  if (ImGui::IsItemDeactivated()) s_.settings_changed();
  change_details(m, *sel);
}

// The counts and the buttons that hide the decided changes or show them again; the changes the list shows, newest first.
std::vector<const project::Change*> SideBar::changes_head(const Model& m) {
  // Pending changes always show; decided ones can be hidden (display only, the files stay).
  std::vector<const project::Change*> rows;
  int pending = 0;
  int hidden = 0;
  for (auto it = m.changes.rbegin(); it != m.changes.rend(); ++it) {  // newest first
    const auto& c = *it;
    bool decided = c.status.value != "pending";
    pending += decided ? 0 : 1;
    if (decided && s_.cleared.changes.contains(c.id)) {
      ++hidden;
      continue;
    }
    rows.push_back(&c);
  }
  ImGui::AlignTextToFramePadding();
  ui::muted("%s", fmt::format(fmt::runtime(tr("{} pending, {} decided")), pending, static_cast<int>(m.changes.size()) - pending).c_str());
  int decided_shown = static_cast<int>(rows.size()) - pending;
  float right = (decided_shown > 0 ? ImGui::GetFrameHeight() * 1.4f : 0) + (hidden > 0 ? ImGui::GetFrameHeight() * 1.4f : 0);
  if (right > 0) ui::same_line_right(right);
  if (decided_shown > 0 && ui::icon_button("ch_hide", Icon::Trash, tr("Hide the decided ones"))) {
    for (const auto* c : rows) {
      if (c->status.value != "pending") s_.cleared.changes.insert(c->id);
    }
    if (const auto* sel = [&]() -> const project::Change* {
          for (const auto& c : m.changes) {
            if (c.id == s_.req.change) return &c;
          }
          return nullptr;
        }();
        sel != nullptr && sel->status.value != "pending") {
      s_.req.change.clear();
    }
    s_.cleared_changed();
  }
  if (hidden > 0) {
    if (decided_shown > 0) ImGui::SameLine(0, 2);
    if (ui::icon_button("ch_restore", Icon::Undo, fmt::format(fmt::runtime(tr("Show the {} hidden changes again")), hidden).c_str())) {
      s_.cleared.changes.clear();
      s_.cleared_changed();
    }
  }
  return rows;
}

// One change of the list: its id, status and reason; a decided one can be hidden from its row.
void SideBar::change_row(const project::Change& c) {
  const float line = ImGui::GetTextLineHeight();
  ImGui::PushID(c.id.c_str());
  bool is_sel = s_.req.change == c.id;
  bool decided = c.status.value != "pending";
  // A row never changes with the mouse over it: the hide button of a decided change has its
  // place reserved at the right end, and the row counts as hovered by its rectangle (also
  // while the mouse is on that button), so the button stays and takes the click.
  ImVec2 mn = ImGui::GetCursorScreenPos();
  float row_w = std::max(40.0f, ImGui::GetContentRegionAvail().x);
  float row_h = line * 2.15f;
  ImVec2 mx(mn.x + row_w, mn.y + row_h);
  float btn = ImGui::GetFrameHeight();
  float hide_w = decided ? btn + 4 : 0.0f;
  // (Also while the hide button is held: an active item would make the window "not hovered".)
  bool hot = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(mn, mx);
  bool hidden_now = false;
  bool hide_hot = false;
  ImVec2 bmin(mx.x - btn - 2, mn.y + (row_h - btn) * 0.5f);
  if (decided && hot) {
    // The button is submitted before the row so it gets the click; its X is drawn after the
    // row, over the row's highlight.
    ImGui::SetCursorScreenPos(bmin);
    if (ImGui::InvisibleButton("hide", ImVec2(btn, btn))) {
      s_.cleared.changes.insert(c.id);
      if (is_sel) s_.req.change.clear();
      s_.cleared_changed();
      hidden_now = true;
    }
    hide_hot = ImGui::IsItemHovered();
    if (hide_hot) {
      ImGui::SetTooltip("%s", tr("Hide"));
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    ImGui::SetCursorScreenPos(mn);
  }
  if (ImGui::Selectable("##c", is_sel, 0, ImVec2(row_w, row_h)) && !hidden_now) {
    s_.req.change = is_sel ? std::string() : c.id;  // a second click folds it
    change_editing_ = false;
  }
  ui::hand_on_hover();
  if (!hide_hot && !c.reason.value.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
    ImGui::TextUnformatted(c.reason.value.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
  auto* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(mn, ImVec2(mx.x - hide_w, mx.y), true);
  ImVec4 sc = c.status.value == "pending" ? theme::col(theme::kOrange) : c.status.value == "approved" ? theme::col(theme::kGreen) : theme::col(theme::kTextMuted);
  dl->AddText(ImVec2(mn.x + 2, mn.y + 1), ImGui::GetColorU32(sc), icon(Icon::Changes));
  float tx = mn.x + ImGui::CalcTextSize(icon(Icon::Changes)).x + 8;
  dl->AddText(ImVec2(tx, mn.y + 1), ImGui::GetColorU32(ImGuiCol_Text), c.id.c_str());
  std::string st = c.status.value == "pending" ? tr("pending") : c.status.value == "approved" ? tr("approved")
                                                                : c.status.value == "rejected" ? tr("rejected")
                                                                                               : c.status.value;
  // The status only where it fits beside the id (the icon has its color anyway).
  float id_w = ImGui::CalcTextSize(c.id.c_str()).x;
  ImVec2 sts = ImGui::CalcTextSize(st.c_str());
  float st_x = mx.x - hide_w - sts.x - 4;
  if (st_x > tx + id_w + 8) dl->AddText(ImVec2(st_x, mn.y + 1), ImGui::GetColorU32(sc), st.c_str());
  std::string reason = ui::ellipsize(c.reason.value, mx.x - hide_w - tx - 4);
  dl->AddText(ImVec2(tx, mn.y + line + 2), ImGui::GetColorU32(ImGuiCol_TextDisabled), reason.c_str());
  dl->PopClipRect();
  if (decided && hot) {
    if (hide_hot) dl->AddRectFilled(bmin, ImVec2(bmin.x + btn, bmin.y + btn), ImGui::GetColorU32(ImGuiCol_ButtonHovered), 3.0f);
    ImVec2 ts = ImGui::CalcTextSize(icon(Icon::Close));
    dl->AddText(ImVec2(bmin.x + (btn - ts.x) * 0.5f, bmin.y + (btn - ts.y) * 0.5f),
                ImGui::GetColorU32(hide_hot ? ImGuiCol_Text : ImGuiCol_TextDisabled), icon(Icon::Close));
  }
  if (ImGui::BeginPopupContextItem("cctx")) {
    ImGui::TextDisabled("%s", c.id.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(with_icon(Icon::Ghost, tr("Show on the schema")).c_str())) {
      s_.req.change = c.id;
      s_.lit.ghost = true;
      s_.lit.ghost_shown.clear();
    }
    if (ImGui::MenuItem(with_icon(Icon::Copy, tr("Copy")).c_str())) ImGui::SetClipboardText(project::write_change(c).c_str());
    if (c.status.value == "pending") {
      ImGui::Separator();
      if (ImGui::MenuItem(with_icon(Icon::Check, tr("Approve")).c_str())) s_.worker.approve_change(c.id);
      if (ImGui::MenuItem(with_icon(Icon::Close, tr("Reject")).c_str())) s_.worker.reject_change(c.id);
    } else if (ImGui::MenuItem(with_icon(Icon::Close, tr("Hide")).c_str())) {
      s_.cleared.changes.insert(c.id);
      if (is_sel) s_.req.change.clear();
      s_.cleared_changed();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// The change selected: approve, reject, edit; why, from where, which blocks; the diff and the cards after it.
void SideBar::change_details(const Model& m, const project::Change& c) {
  if (s_.ask.edit_change == c.id) {
    s_.ask.edit_change.clear();
    if (c.status.value == "pending") {
      change_editing_ = true;
      change_edit_id_ = c.id;
      change_edit_buf_ = diff_lines(c);
    }
  }
  ImGui::BeginChild("cdetail", ImVec2(0, 0));
  // Actions.
  if (c.status.value == "pending") {
    if (ui::primary_button(with_icon(Icon::Check, tr("Approve")))) s_.worker.approve_change(c.id);
    ui::hand_on_hover();
    ui::same_line_if_fits(ui::button_width(with_icon(Icon::Close, tr("Reject")).c_str()));
    if (ImGui::Button(with_icon(Icon::Close, tr("Reject")).c_str())) s_.worker.reject_change(c.id);
    ui::hand_on_hover();
    // The three icons stay together.
    ui::same_line_if_fits(ui::icon_button_width(Icon::Ghost, nullptr) + ui::icon_button_width(Icon::Pencil, nullptr) + ui::icon_button_width(Icon::Copy, nullptr) + 4);
  }
  if (ui::icon_button("ghost", Icon::Ghost, tr("Show on the schema"), s_.lit.ghost)) {
    s_.lit.ghost = !s_.lit.ghost;
    s_.lit.ghost_shown.clear();
  }
  if (c.status.value == "pending") {
    ImGui::SameLine(0, 2);
    if (ui::icon_button("cedit", Icon::Pencil, tr("Edit"), change_editing_)) {
      change_editing_ = !change_editing_;
      if (change_editing_) {
        change_edit_id_ = c.id;
        change_edit_buf_ = diff_lines(c);
      }
    }
  }
  ImGui::SameLine(0, 2);
  ui::copy_button("ccopy", project::write_change(c));
  ImGui::Spacing();
  if (change_editing_ && change_edit_id_ == c.id) {
    ImGui::PushFont(theme::mono_font());
    float h = std::max(120.0f, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 1.5f);
    ImGui::InputTextMultiline("##cedit", &change_edit_buf_, ImVec2(-1, h));
    ImGui::PopFont();
    if (ImGui::Button(with_icon(Icon::Check, tr("Save")).c_str())) {
      s_.worker.edit_change(c.id, change_edit_buf_);
      change_editing_ = false;
    }
    ui::hand_on_hover();
    ui::same_line_if_fits(ui::button_width(tr("Cancel")));
    if (ImGui::Button(tr("Cancel"))) change_editing_ = false;
    ui::hand_on_hover();
    ImGui::EndChild();
    return;
  }
  // Why, from where, which blocks; then the diff and the cards after it.
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(c.reason.value.c_str());
  ImGui::PopTextWrapPos();
  auto from = base::split_ws(c.from.value);
  if (!from.empty()) {
    ui::muted("%s", tr("from"));
    for (const auto& part : from) {
      ui::same_line_if_fits(ui::button_width(part.c_str()), 6);
      if (base::is_record_id(part) && part[0] == 'T') {
        if (ImGui::SmallButton(part.c_str())) {
          s_.req.ticket = part;
          s_.ask.bottom_tab = "tickets";
        }
        ui::hand_on_hover();
      } else {
        ImGui::TextUnformatted(part.c_str());
      }
    }
  }
  if (!m.ghost.error.empty() && m.ghost.id == c.id) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(theme::col(theme::kRed), "%s", m.ghost.error.c_str());
    ImGui::PopTextWrapPos();
  }
  if (m.ghost.id == c.id && (!m.ghost.touched.empty() || !m.ghost.blocks.empty())) {
    ui::muted("%s", tr("blocks"));
    auto chip = [&](const std::string& id, bool fresh) {
      ImGui::SameLine(0, 6);
      if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(id.c_str()).x + 20 > ImGui::GetContentRegionMax().x) ImGui::NewLine();
      ImGui::PushStyleColor(ImGuiCol_Button, fresh ? theme::col(theme::kGreen, 0.5f) : theme::col(theme::kLift, 0.08f));
      if (ImGui::SmallButton(((fresh ? "+ " : "") + id).c_str()) && m.snap->block(id) != nullptr) s_.go_to(m, id);
      ImGui::PopStyleColor();
      ui::hand_on_hover();
    };
    for (const auto& b : m.ghost.blocks) chip(b.id, true);
    for (const auto& t : m.ghost.touched) chip(t, false);
  }
  ImGui::Spacing();
  if (ui::section(tr("Diff"))) {
    ui::diff_text(diff_lines(c));
  }
  if (!m.change_cards.empty() && ui::section(tr("Cards after the change"), false)) ui::diff_text(m.change_cards);
  ImGui::EndChild();
}

// --- the assistant's proposals (ADR 0039) -------------------------------------------------------------

void SideBar::proposals(const Model& m) {
  if (m.proposals.empty()) {
    ui::muted("%s", tr("no proposals yet"));
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ui::muted("%s", tr("No proposals yet"));
    ImGui::PopTextWrapPos();
    return;
  }
  // The list, then the selected proposal: its request, its edits as diffs, approve / reject.
  float list_h = std::min(static_cast<float>(m.proposals.size()) * ImGui::GetTextLineHeightWithSpacing() * 2.2f + 8,
                          ImGui::GetContentRegionAvail().y * 0.4f);
  ImGui::BeginChild("plist", ImVec2(0, list_h));
  for (const auto& p : m.proposals) {
    ImGui::PushID(p.id.c_str());
    bool sel = s_.req.change == p.id;
    if (ImGui::Selectable("##p", sel, 0, ImVec2(0, ImGui::GetTextLineHeight() * 2.1f))) s_.req.change = sel ? "" : p.id;
    ImVec2 mn = ImGui::GetItemRectMin();
    float w = ImGui::GetItemRectSize().x;
    auto* dl = ImGui::GetWindowDrawList();
    ImVec4 sc = p.status == "pending" ? theme::col(theme::kYellow) : p.status == "approved" ? theme::col(theme::kGreen) : theme::col(theme::kTextMuted);
    const char* st = p.status == "pending" ? tr("waits") : p.status == "approved" ? tr("approved") : tr("rejected");
    std::string head = fmt::format("{}  {}", p.id, st);
    dl->AddText(ImVec2(mn.x + 4, mn.y), ImGui::GetColorU32(sc), head.c_str());
    dl->AddText(ImVec2(mn.x + 4, mn.y + ImGui::GetTextLineHeight()), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                ui::ellipsize(p.summary.empty() ? p.request : p.summary, w - 8).c_str());
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::Separator();
  const agents::NotesProposal* cur = nullptr;
  for (const auto& p : m.proposals) {
    if (p.id == s_.req.change) cur = &p;
  }
  if (cur == nullptr) {
    ui::muted("%s", tr("Select a proposal to see what it changes."));
    return;
  }
  ImGui::PushTextWrapPos(0);
  ImGui::TextUnformatted(cur->summary.c_str());
  ui::muted("%s", fmt::format(fmt::runtime(tr("request: {}")), cur->request).c_str());
  ImGui::PopTextWrapPos();
  proposal_buttons(s_, &m, cur->id);
  ImGui::Spacing();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::BeginChild("pdiff", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
  if (m.req.change == cur->id) {
    ui::diff_text(m.proposal_preview);
  } else {
    ui::muted("%s", tr("loading..."));
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
}

}  // namespace kk::gui
