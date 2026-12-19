// The bottom panel of karkas-gui (14.4): tickets, agents, build & tests, costs, drift.
// Rows can be removed from a panel and a panel cleared — display only, the ticket files,
// run journals, test results and karkas.log stay — and running agents can be stopped
// (docs/adr/0019).
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <csignal>
#include <map>
#include <set>

#include "anim.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/metrics.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "widgets.hpp"

namespace kk::gui {

namespace {

constexpr double kKillAfterS = 5.0;  // "Kill" appears when a stopped command still runs

ImGuiTableFlags table_flags() {
  return ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable;
}

// A proportional column with its own initial weight. Without one ImGui derives the weights from the
// measured content (SizingStretchProp): a table first laid out while its tile had no room measured
// nothing, the weights became 0/0 = NaN, were saved in gui_layout.ini, and the next resize of a
// column aborted (TableUpdateColumnsWeightFromWidth).
void stretch_column(const char* label, float weight) { ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthStretch, weight); }

// Narrow last column of a table with the "remove from this list" button.
void remove_column() { ImGui::TableSetupColumn("##rm", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 1.2f); }

bool remove_button(const std::string& id) {
  return ui::icon_button(("rm" + id).c_str(), Icon::Close, tr("Remove from this list"));
}

std::string elapsed(std::int64_t since) {
  auto s = std::max<std::int64_t>(0, base::unix_now() - since);
  return s < 120 ? fmt::format("{} s", s) : fmt::format("{} min", s / 60);
}

}  // namespace

void Ui::cleared_changed() { w_.save_cleared(cleared_); }

void Ui::interrupt_process(int pid) {
  // SIGINT to the command only (not its process group): the CLI stops its agents
  // gracefully; builds it started finish on their own.
  if (pid <= 0 || pid == base::current_pid()) return;
  base::pid_interrupt(pid);  // Windows: ends it (no Ctrl+C for another console)
  interrupted_[pid] = ImGui::GetTime();
}

void Ui::panel_actions(const char* key, int shown, int hidden, const std::function<void()>& clear_all,
                       const std::function<void()>& restore) {
  if (shown <= 0 && hidden <= 0) return;  // no buttons: what follows starts on a line of its own
  // Only the view is cleared, and it can be brought back: nothing to ask about.
  const std::string back = fmt::format(fmt::runtime(tr("Restore ({})")), hidden);
  const float w = (shown > 0 ? ui::icon_button_width(Icon::Trash, nullptr) : 0) + (hidden > 0 ? ui::icon_button_width(Icon::Undo, nullptr) + 2 : 0);
  ui::same_line_right(w);
  if (hidden > 0) {
    if (ui::icon_button((std::string("restore_") + key).c_str(), Icon::Undo, back.c_str())) restore();
    if (shown > 0) ImGui::SameLine(0, 2);
  }
  if (shown > 0 && ui::icon_button((std::string("clear_") + key).c_str(), Icon::Trash, tr("Clear the list"))) clear_all();
}

void Ui::draw_bottom(const Model& m) {
  // Every tab of the bottom panel is a tile of its own (ADR 0032): docked together under the
  // schema by default, dragged by its tab anywhere, floating or a window of the desktop.
  if (!settings_.show_bottom) return;
  int errors = 0;
  int warnings = 0;
  for (const auto& d : m.snap->drift) (d.severity == "E" ? errors : warnings)++;
  std::size_t tickets = 0;
  for (const auto& t : m.snap->tickets) tickets += cleared_.hides(t) ? 0 : 1;
  // Notes (ADR 0038): broken [[links]] are their problems; no tickets, builds or runs.
  std::string drift_label = tr("Problems");
  if (errors + warnings > 0) drift_label += fmt::format(" {}", errors + warnings);
  struct Tab {
    Tile tile;
    const char* key;
    Icon ic;
    std::string label;
    void (Ui::*body)(const Model&);
  };
  std::string run_label = tr("Run");
  if (run_ && run_->busy()) run_label += run_->phase() == RunPhase::Building ? std::string(" ●") : std::string(" ●");
  const std::array<Tab, 7> tabs = {{
      {Tile::Tickets, "tickets", Icon::Ticket, tickets == 0 ? std::string(tr("Tickets")) : fmt::format("{} {}", tr("Tickets"), tickets), &Ui::bottom_tickets},
      {Tile::Agents, "agents", Icon::Agent, m.active.empty() ? std::string(tr("Agents")) : fmt::format("{} {}", tr("Agents"), m.active.size()),
       &Ui::bottom_agents},
      {Tile::Build, "build", Icon::Hammer, tr("Build & tests"), &Ui::bottom_tests},
      {Tile::Costs, "costs", Icon::Coins, tr("Costs"), &Ui::bottom_costs},
      {Tile::Drift, "drift", Icon::Wave, drift_label, &Ui::bottom_drift},
      {Tile::Run, "run", Icon::Play, run_label, &Ui::bottom_run},
      {Tile::Terminal, "terminal", Icon::Terminal, tr("Terminal"), &Ui::bottom_terminal},
  }};
  if (!bottom_select_.empty() && !tab_visible(bottom_select_.c_str())) set_tab_visible(bottom_select_.c_str(), true);
  bool keep_select = false;
  // Tabs that share a row: when their names do not fit, the icons go first, then the names of all of them: every
  // tab is its icon, as wide as the icon, the name is in the tooltip and the line shows the chosen one.
  auto row_of = [](const Tab& tab) -> ImGuiDockNode* {
    const ImGuiWindow* w = ImGui::FindWindowByName((std::string("###tile_") + tab.key).c_str());
    return w != nullptr && w->DockIsActive ? w->DockNode : nullptr;
  };
  auto names_fit = [&](const ImGuiDockNode* node, bool icons) {
    float w = ImGui::GetStyle().WindowPadding.x * 2;
    for (const auto& tab : tabs) {
      if (!tab_visible(tab.key) || row_of(tab) != node) continue;
      w += ImGui::TabItemCalcSize((icons ? with_icon(tab.ic, tab.label) : tab.label).c_str(), true).x + ImGui::GetStyle().ItemInnerSpacing.x;
    }
    return w <= node->Size.x;
  };
  for (const auto& tab : tabs) {
    if (!tab_visible(tab.key)) continue;
    // Notes (ADR 0038, 0039): problems, and the assistant's runs and costs.
    if (notes_ && tab.tile != Tile::Drift && tab.tile != Tile::Agents && tab.tile != Tile::Costs) continue;
    // Brings its tab forward; kept until its window exists (the first frames of a new layout).
    bool select = bottom_select_ == tab.key;
    if (select) ImGui::SetNextWindowFocus();
    if (select && ImGui::FindWindowByName((std::string("###tile_") + tab.key).c_str()) == nullptr) keep_select = true;
    // A tile added after the layout was saved (the Run tab, ADR 0037): docked with the bottom tabs
    // the first time it is drawn, not floating in the middle.
    std::string window = std::string("###tile_") + tab.key;
    if (ImGui::FindWindowByName(window.c_str()) == nullptr && ImGui::FindWindowSettingsByID(ImHashStr(window.c_str())) == nullptr &&
        tile_request_[static_cast<std::size_t>(tab.tile)] == 0 && tile_mode(tab.tile) == TileMode::Docked) {
      tile_request_[static_cast<std::size_t>(tab.tile)] = 1;
    }
    bool open = true;
    std::string name = with_icon(tab.ic, tab.label);
    bool name_hidden = false;
    if (const auto* node = row_of(tab); node != nullptr && !names_fit(node, true)) {
      name_hidden = !names_fit(node, false);
      name = name_hidden ? std::string(icon(tab.ic)) : tab.label;
    }
    // An icon has no cross, so no room is kept for one: "Hide" is in its menu.
    bool visible = begin_tile(tab.tile, name, name_hidden ? nullptr : &open, theme::kSideBg, ImVec2(10, 6));
    if (name_hidden && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tab.label.c_str());
    if (visible) {
      ImGui::PushID(tab.key);
      (this->*tab.body)(m);
      ImGui::PopID();
    }
    ImGui::End();
    if (!open) set_tab_visible(tab.key, false);  // closed by its tab: the Windows menu shows it again
  }
  if (!keep_select) bottom_select_.clear();
  // The line under the chosen tab glides to it.
  std::set<const ImGuiDockNode*> rows;
  for (const auto& tab : tabs) {
    const ImGuiDockNode* node = row_of(tab);
    if (node == nullptr || node->TabBar == nullptr || node->HostWindow == nullptr || node->IsNoTabBar() || !rows.insert(node).second) continue;
    const ImGuiTabBar* bar = node->TabBar;
    for (const ImGuiTabItem& t : bar->Tabs) {
      if (t.ID != bar->VisibleTabId || t.Width <= 0) continue;
      const ImGuiID id = ImHashStr("underline", 0, node->ID);
      const float l = anim::to(id, t.Offset - bar->ScrollingAnim, 0.18f);
      const float r = anim::to(id + 1, t.Offset - bar->ScrollingAnim + t.Width, 0.18f);
      auto* dl = node->HostWindow->DrawList;
      dl->PushClipRect(bar->BarRect.Min, bar->BarRect.Max);
      if (!names_fit(node, true) && !names_fit(node, false)) {  // icons alone: the chosen one also has a ground of its own
        dl->AddRectFilled(ImVec2(bar->BarRect.Min.x + l, bar->BarRect.Min.y + 1), ImVec2(bar->BarRect.Min.x + r, bar->BarRect.Max.y - 1),
                          theme::with_alpha(theme::kAccentSoft, 0.14f), ImGui::GetStyle().TabRounding, ImDrawFlags_RoundCornersTop);
      }
      dl->AddRectFilled(ImVec2(bar->BarRect.Min.x + l + 8, bar->BarRect.Max.y - 2), ImVec2(bar->BarRect.Min.x + r - 8, bar->BarRect.Max.y), theme::kAccentSoft, 1.0f);
      dl->PopClipRect();
    }
  }
}

// --- tickets ---------------------------------------------------------------------------------

void Ui::refresh_ticket_graph(const Model& m) {
  if (graph_serial_ == m.serial) return;
  graph_serial_ = m.serial;
  ready_count_ = 0;
  waits_for_.clear();
  project::TicketStore store(root_);
  auto all = store.list();
  if (!all) return;
  auto schema = project::load_schema(root_);
  auto g = project::ticket_graph(*all, schema ? &*schema : nullptr);
  ready_count_ = static_cast<int>(g.ready.size());
  for (const auto& [id, needs] : g.waiting) waits_for_[id] = base::join(needs, ", ");
}

void Ui::chat_command_now(const std::string& command) {
  if (!chat_) return;
  show_chat_ = true;
  chat_window_focus_ = true;
  (void)chat_->send(ChatMode::Task, command, ChatScope{});
}

void Ui::bottom_tickets(const Model& m) {
  refresh_ticket_graph(m);
  std::vector<const analysis::TicketRow*> rows;
  int hidden = 0;
  for (const auto& t : m.snap->tickets) {
    if (cleared_.hides(t)) {
      ++hidden;
    } else {
      rows.push_back(&t);
    }
  }
  std::map<std::string, double> ticket_cost;  // every run of the ticket, also cleared ones
  double cost_total = 0;
  for (const auto& r : m.runs) {
    if (!r.ticket.empty()) ticket_cost[r.ticket] += r.cost_usd;
  }
  for (const auto* t : rows) cost_total += ticket_cost[t->id];
  if (rows.empty() && hidden == 0) {
    if (ui::empty_state(Icon::Ticket, tr("No tickets yet"), tr("Give a task")) && chat_) show_chat_ = chat_focus_ = chat_window_focus_ = true;
    return;
  }
  ImGui::AlignTextToFramePadding();
  ui::muted("%s", fmt::format(fmt::runtime(tr("Tickets: {}, ${:.4f}")), rows.size(), cost_total).c_str());
  if (ready_count_ > 0) {
    const std::string label = fmt::format(fmt::runtime(tr("Run ready ({})")), ready_count_);
    ui::same_line_if_fits(ui::icon_button_width(Icon::Play, nullptr));
    if (ui::icon_button("run_ready", Icon::Play, label.c_str())) {
      chat_command_now("/ticket run-ready");
    }
  }
  panel_actions(
      "tickets", static_cast<int>(rows.size()), hidden,
      [&] {
        cleared_.clear_all_tickets(base::unix_now());
        req_.ticket.clear();
        cleared_changed();
      },
      [&] {
        cleared_.restore_tickets();
        cleared_changed();
      });
  if (rows.empty()) return;
  // The list and the selected ticket side by side; the splitter between them is dragged.
  float avail_w = ImGui::GetContentRegionAvail().x;
  float avail_h = ImGui::GetContentRegionAvail().y;
  constexpr float kMinList = 260.0f;
  constexpr float kMinText = 240.0f;
  float& list_w = settings_.tickets_list_w;
  if (list_w <= 0) list_w = avail_w * 0.62f;
  list_w = std::clamp(list_w, kMinList, std::max(kMinList, avail_w - kMinText));
  ImGui::BeginChild("tlist", ImVec2(list_w, avail_h));
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH |
                                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX;
  // The title keeps at least kTitleMin: time, cost and kind are shown only when they fit
  // beside it (the selected ticket's details show them all).
  float status_w = 0;
  for (const auto* t : rows) status_w = std::max(status_w, ImGui::CalcTextSize(tr_ticket_status(t->status)).x);
  float dot_w = ImGui::CalcTextSize(icon(Icon::Dot)).x + 4;
  const float id_w = ImGui::CalcTextSize("T-0000").x + 4;
  const float kind_w = std::max(ImGui::CalcTextSize(tr("feature")).x, ImGui::CalcTextSize(tr("bug")).x) + 4;
  const float st_w = status_w + dot_w + 4;
  const float time_w = ImGui::CalcTextSize("00.00 00:00").x + 4;
  const float cost_w = ImGui::CalcTextSize("0.0000").x + 4;
  const float pad = ImGui::GetStyle().CellPadding.x * 2 + 2;
  constexpr float kTitleMin = 170.0f;
  float room = list_w - (id_w + st_w + ImGui::GetFrameHeight() * 1.2f + pad * 4) - ImGui::GetStyle().ScrollbarSize;
  auto fits = [&](float w) {
    if (room - (w + pad) < kTitleMin) return false;
    room -= w + pad;
    return true;
  };
  const bool show_time = fits(time_w);
  const bool show_cost = fits(cost_w);
  const bool show_kind = fits(kind_w);
  const int title_col = show_kind ? 3 : 2;
  if (ImGui::BeginTable("t", 4 + (show_time ? 1 : 0) + (show_cost ? 1 : 0) + (show_kind ? 1 : 0), flags, ImVec2(0, 0))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthFixed, id_w);
    if (show_kind) ImGui::TableSetupColumn(tr("kind"), ImGuiTableColumnFlags_WidthFixed, kind_w);
    ImGui::TableSetupColumn(tr("status"), ImGuiTableColumnFlags_WidthFixed, st_w);
    ImGui::TableSetupColumn(tr("title"), ImGuiTableColumnFlags_WidthStretch);
    if (show_time) ImGui::TableSetupColumn(tr("time"), ImGuiTableColumnFlags_WidthFixed, time_w);
    if (show_cost) ImGui::TableSetupColumn("$", ImGuiTableColumnFlags_WidthFixed, cost_w);
    remove_column();
    ImGui::TableHeadersRow();
    ImGuiTable* table = ImGui::GetCurrentTable();
    for (const auto* t : rows) {
      ImGui::PushID(t->id.c_str());
      bool sel = req_.ticket == t->id;
      // The selected row opens up: its whole title, wrapped in the title column.
      float title_w = table != nullptr ? table->Columns[title_col].WidthGiven : 200.0f;
      float line = ImGui::GetTextLineHeight();
      float row_h = sel ? std::max(line, ImGui::CalcTextSize(t->title.c_str(), nullptr, false, title_w).y) : line;
      ImGui::TableNextRow(0, row_h + ImGui::GetStyle().CellPadding.y * 2);
      ImGui::TableNextColumn();
      if (ImGui::Selectable(t->id.c_str(), sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                            ImVec2(0, row_h))) {
        req_.ticket = sel ? std::string() : t->id;  // a second click folds the row again
      }
      bool hot = ImGui::IsItemHovered();
      ui::hand_on_hover();
      bool remove = false;
      if (ImGui::BeginPopupContextItem("ctx")) {
        ImGui::TextDisabled("%s", t->id.c_str());
        ImGui::Separator();
        if (ImGui::MenuItem(with_icon(Icon::Chat, tr("Write about this ticket in the chat")).c_str())) {
          chat_scope_ = {ChatScope::Kind::Ticket, t->id};  // a message is added to the ticket, which runs again
          show_chat_ = true;
          chat_focus_ = true;
          chat_window_focus_ = true;
        }
        if (ImGui::MenuItem(with_icon(Icon::Copy, tr("Copy")).c_str())) ImGui::SetClipboardText((t->id + " " + t->title).c_str());
        if (ImGui::MenuItem(with_icon(Icon::Close, tr("Remove from this list")).c_str())) remove = true;
        ImGui::EndPopup();
      }
      if (show_kind) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(tr(t->kind.c_str()));
      }
      ImGui::TableNextColumn();
      ui::status_pill(tr_ticket_status(t->status), ticket_status_color(t->status));
      ImGui::TableNextColumn();
      if (auto w = waits_for_.find(t->id); w != waits_for_.end()) {  // needs not closed yet (docs/adr/0063)
        ImGui::TextColored(theme::col(theme::kOrange), "%s", fmt::format(fmt::runtime(tr("waits for {}")), w->second).c_str());
        ImGui::SameLine();
      }
      if (sel) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + title_w);
        ImGui::TextUnformatted(t->title.c_str());
        ImGui::PopTextWrapPos();
      } else {
        auto shown = ui::ellipsize(t->title, title_w);
        ImGui::TextUnformatted(shown.c_str());
        if (hot && shown != t->title) ImGui::SetItemTooltip("%s", t->title.c_str());
      }
      if (show_time) {
        ImGui::TableNextColumn();
        // When it was done (closed) or asked (created); both in the tooltip.
        bool closed = t->status == "closed" && t->closed_at > 0;
        std::string at = when(closed ? t->closed_at : t->created_at);
        ImGui::TextDisabled("%s", at.c_str());
        if (ImGui::IsItemHovered()) {
          std::string tip = fmt::format(fmt::runtime(tr("created {}")), when(t->created_at));
          if (t->closed_at > 0) tip += "\n" + fmt::format(fmt::runtime(tr("closed {} (after {})")), when(t->closed_at), duration_text(t->closed_at - t->created_at));
          ImGui::SetTooltip("%s", tip.c_str());
        }
      }
      if (show_cost) {
        ImGui::TableNextColumn();
        if (auto it = ticket_cost.find(t->id); it != ticket_cost.end() && it->second > 0) ImGui::TextDisabled("%.4f", it->second);
      }
      ImGui::TableNextColumn();
      remove = remove_button(t->id) || remove;
      if (remove) {
        cleared_.clear_ticket(*t);
        if (req_.ticket == t->id) req_.ticket.clear();
        cleared_changed();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::EndChild();
  ImGui::SameLine(0, 2);
  ui::vsplitter("tsplit", &list_w, kMinList, kMinText, avail_w, avail_h);
  if (ImGui::IsItemDeactivated()) settings_changed();
  ImGui::SameLine(0, 2);
  ImGui::BeginChild("ticket", ImVec2(0, avail_h), ImGuiChildFlags_Borders);
  const analysis::TicketRow* cur = nullptr;
  for (const auto* t : rows) {
    if (t->id == req_.ticket) cur = t;
  }
  if (m.ticket_text.empty() || cur == nullptr) {
    ImGui::PushTextWrapPos(0.0f);
    ui::muted("%s", tr("Choose a ticket"));
    ImGui::PopTextWrapPos();
  } else {
    // Actions first (always in reach), then id, kind, status, the title and the ticket.
    bool editing = ticket_edit_id_ == cur->id;
    ui::copy_button("tcopy", m.ticket_text);
    if (!editing) ImGui::SameLine(0, 2);
    if (!editing && ui::icon_button("tedit", Icon::Pencil, tr("Edit the ticket"))) {
      ticket_edit_id_ = cur->id;
      ticket_edit_buf_ = m.ticket_text;
      ticket_edit_seen_ = m.ticket_edit_saved;
      ticket_edit_wait_ = false;
      editing = true;
    }
    if (cur->status != "closed" && chat_) {
      ImGui::SameLine(0, 2);
      if (ui::icon_button("trun", Icon::Play, tr("Run again"))) {
        show_chat_ = true;
        chat_->send(ChatMode::Task, "/ticket run " + cur->id);
      }
      ImGui::SameLine(0, 2);
      if (ui::icon_button("tclose", Icon::Check, tr("Close ticket"))) {
        chat_->send(ChatMode::Task, "/ticket close " + cur->id);
      }
    }
    ImGui::PushFont(theme::heading_font());
    ImGui::TextUnformatted(cur->id.c_str());
    ImGui::PopFont();
    ImGui::SameLine();
    ui::badge(tr(cur->kind.c_str()), with_alpha(theme::accent(1.0f), 0.25f), theme::col(theme::kText));
    ui::same_line_if_fits(ui::pill_width(tr_ticket_status(cur->status)));
    ui::status_pill(tr_ticket_status(cur->status), ticket_status_color(cur->status));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(cur->title.c_str());
    ImGui::PopTextWrapPos();
    // Its last agent ran on an AI the agents no longer go to (ADR 0081): said, with the way on.
    if (const std::string was = last_ticket_model(m.ticket_text); cur->status != "closed" && chat_ && !editing && ai_changed(was, cfg_)) {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextColored(theme::col(theme::kOrange), "%s %s", icon(Icon::Info), other_ai_text(was).c_str());
      ImGui::PopTextWrapPos();
      if (ui::primary_button(with_icon(Icon::Play, tr("Continue with the new AI")))) {
        show_chat_ = true;
        chat_->send(ChatMode::Task, "/ticket run " + cur->id);
      }
    }
    ImGui::Separator();
    if (editing) {
      ticket_editor(m, cur->id);
    } else {
      ImGui::BeginChild("ttext", ImVec2(0, 0));
      ui::ksl_wrapped(m.ticket_text);
      ImGui::EndChild();
    }
  }
  ImGui::EndChild();
}

void Ui::ticket_editor(const Model& m, const std::string& id) {
  if (ticket_edit_wait_ && m.ticket_edit_saved != ticket_edit_seen_) {
    ticket_edit_id_.clear();  // written: the ticket shows as it is on disk now
    ticket_edit_wait_ = false;
    return;
  }
  // The buttons first: always in reach in a small panel.
  ImGui::BeginDisabled(ticket_edit_buf_ == m.ticket_text);
  if (ui::primary_button(with_icon(Icon::Check, tr("Check and save")))) {
    w_.save_ticket(id, ticket_edit_buf_);
    ticket_edit_seen_ = m.ticket_edit_saved;
    ticket_edit_wait_ = true;
  }
  ImGui::EndDisabled();
  ui::same_line_if_fits(ui::button_width(tr("Cancel")));
  if (ImGui::Button(tr("Cancel"))) {
    ticket_edit_id_.clear();
    return;
  }
  if (ticket_edit_wait_ && !m.ticket_edit_error.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kRed), "%s", m.ticket_edit_error.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::PushFont(theme::mono_font());
  ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::col(theme::kEditorBg));
  if (ImGui::InputTextMultiline("##ticket_text", &ticket_edit_buf_, ImVec2(-1, std::max(60.0f, ImGui::GetContentRegionAvail().y)),
                                ImGuiInputTextFlags_AllowTabInput)) {
    ticket_edit_wait_ = false;  // a new attempt: the old error no longer applies
  }
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

// --- agents ----------------------------------------------------------------------------------

void Ui::bottom_agents(const Model& m) {
  std::set<int> live;
  if (m.active.empty() && m.runs.empty()) {
    (void)ui::empty_state(Icon::Agent, tr("No agent has run yet"));
    return;
  }
  for (std::size_t i = 0; i < m.active.size(); ++i) {
    const auto& a = m.active[i];
    live.insert(a.pid);
    ImGui::PushID(static_cast<int>(i));
    ImGui::AlignTextToFramePadding();
    status_dot("", true, pulse_);
    std::string label = fmt::format("{}  {}  ({})  {}", a.role, a.block, a.model, a.ticket);
    if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_AllowOverlap,
                          ImVec2(ImGui::CalcTextSize(label.c_str()).x, 0))) {
      open_live(a.journal.filename().string());
    }
    ui::hand_on_hover();
    const std::string since = fmt::format("{} · {}", when(a.started), elapsed(a.started));
    ui::same_line_if_fits(ImGui::CalcTextSize(since.c_str()).x);
    ui::muted("%s", since.c_str());
    ui::same_line_if_fits(ui::icon_button_width(Icon::Eye, nullptr), 16);
    if (ui::icon_button("watch", Icon::Eye, tr("Watch"))) open_live(a.journal.filename().string());
    ui::same_line_if_fits(a.stopping ? ImGui::CalcTextSize(tr("stopping...")).x : ui::icon_button_width(Icon::Stop, nullptr), 6);
    if (a.stopping) {
      ImGui::TextColored(theme::col(theme::kYellow), "%s", tr("stopping..."));
    } else if (ui::icon_button("stop", Icon::Stop, ui::tip(tr("Stop"), tr("After its current step")).c_str())) {
      w_.stop_run(a.journal);
    }
    if (a.pid > 0 && a.pid != base::current_pid()) {
      ui::same_line_if_fits(ui::icon_button_width(Icon::Close, nullptr), 2);
      auto it = interrupted_.find(a.pid);
      if (it == interrupted_.end()) {
        if (ui::icon_button("int", Icon::Close, ui::tip(tr("Stop command"), fmt::format(fmt::runtime(tr("All agents of the command {}")), a.pid).c_str()).c_str())) {
          interrupt_process(a.pid);
        }
      } else if (ImGui::GetTime() - it->second > kKillAfterS) {
        if (ui::icon_button("kill", Icon::Error, ui::tip(tr("Kill"), tr("At once, the current step is lost")).c_str())) {
          base::pid_kill(a.pid);
        }
      } else {
        ui::muted("%s", tr("stopping the command..."));
      }
    }
    ImGui::PopID();
  }
  std::erase_if(interrupted_, [&](const auto& kv) { return !live.contains(kv.first); });
  if (!m.active.empty()) {
    ImGui::Spacing();
    ImGui::Separator();
  }
  std::vector<const analysis::RunRow*> rows;
  int hidden = 0;
  for (auto it = m.runs.rbegin(); it != m.runs.rend(); ++it) {
    if (cleared_.hides(*it)) {
      ++hidden;
    } else if (rows.size() < 200) {
      rows.push_back(&*it);
    }
  }
  double runs_cost = 0;
  for (const auto* r : rows) runs_cost += r->cost_usd;
  ui::muted("%s", fmt::format(fmt::runtime(tr("Runs: {}, ${:.4f}")), rows.size(), runs_cost).c_str());
  panel_actions(
      "runs", static_cast<int>(rows.size()), hidden,
      [&] {
        cleared_.clear_all_runs(base::unix_now());
        cleared_changed();
      },
      [&] {
        cleared_.restore_runs();
        cleared_changed();
      });
  if (rows.empty()) return;
  if (ImGui::BeginTable("runs", 11, table_flags())) {
    ImGui::TableSetupScrollFreeze(0, 1);
    for (const auto& [h, w] : {std::pair{"time", 1.2f}, {"duration", 0.9f}, {"ticket", 0.9f}, {"role", 1.0f}, {"block", 1.6f}, {"tier", 0.8f},
                               {"outcome", 1.0f}, {"tokens in/out", 1.3f}, {"cache read", 0.9f}, {"usd", 0.8f}}) {
      stretch_column(tr(h), w);
    }
    remove_column();
    ImGui::TableHeadersRow();
    for (const auto* r : rows) {
      ImGui::PushID(r->journal.empty() ? std::to_string(r->id).c_str() : r->journal.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      // The whole row opens the run in the live feed of the chat window.
      if (ImGui::Selectable(when(r->ts).c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap) &&
          !r->journal.empty()) {
        open_live(r->journal);
      }
      ui::hand_on_hover();
      for (const auto& cell : {duration_text(r->duration_ms / 1000), r->ticket, r->role, r->block, r->tier, r->outcome,
                               // What the cache did not give, also what was written to it: a client's own input is a few tokens.
                               fmt::format("{}/{}", r->input_tokens + r->cache_write_tokens, r->output_tokens), std::to_string(r->cache_read_tokens),
                               models::unpriced(*r) ? std::string("—") : fmt::format("{:.4f}", r->cost_usd)}) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(cell.c_str());
      }
      ImGui::TableNextColumn();
      if (!r->journal.empty() && remove_button(r->journal)) {
        cleared_.clear_run(*r);
        cleared_changed();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
}

// --- build & tests ----------------------------------------------------------------------------

void Ui::bottom_tests(const Model& m) {
  std::vector<const analysis::TestRow*> rows;
  int hidden = 0;
  for (const auto& t : m.snap->tests) {
    if (cleared_.hides(t)) {
      ++hidden;
    } else {
      rows.push_back(&t);
    }
  }
  if (rows.empty() && hidden == 0) {
    if (ui::empty_state(Icon::Flask, tr("The tests have not been run"), tr("Run the tests"))) chat_command_now("/test");
    return;
  }
  ui::muted("%s", fmt::format(fmt::runtime(tr("Blocks: {}")), rows.size()).c_str());
  panel_actions(
      "tests", static_cast<int>(rows.size()), hidden,
      [&] {
        cleared_.clear_all_tests(base::unix_now());
        cleared_changed();
      },
      [&] {
        cleared_.restore_tests();
        cleared_changed();
      });
  if (rows.empty()) return;
  if (ImGui::BeginTable("tests", 7, table_flags())) {
    ImGui::TableSetupScrollFreeze(0, 1);
    for (const auto& [h, w] : {std::pair{"block", 1.6f}, {"time", 1.0f}, {"contract", 0.8f}, {"unit", 0.8f}, {"integration", 0.9f}, {"failures", 2.4f}}) {
      stretch_column(tr(h), w);
    }
    remove_column();
    ImGui::TableHeadersRow();
    for (const auto* t : rows) {
      ImGui::PushID(t->block.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextColored(t->fresh ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : theme::col(theme::kTextMuted), "%s%s%s", t->block.c_str(),
                         t->fresh ? "" : " ", t->fresh ? "" : tr("(stale)"));
      ImGui::TableNextColumn();
      ImGui::TextDisabled("%s", when(t->ts).c_str());
      for (const auto& c : {t->contract, t->unit, t->integration}) {
        ImGui::TableNextColumn();
        if (c.total > 0) {
          ImGui::TextColored(c.pass == c.total ? theme::col(theme::kGreen) : theme::col(theme::kRed), "%s %d/%d", icon(c.pass == c.total ? Icon::Check : Icon::Close),
                             c.pass, c.total);
        }
      }
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(t->build_failed ? tr("build failed") : (t->failures.empty() ? "" : t->failures.front().c_str()));
      ImGui::TableNextColumn();
      if (remove_button(t->block)) {
        cleared_.clear_test(*t);
        cleared_changed();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
}

// --- costs ------------------------------------------------------------------------------------

void Ui::bottom_costs(const Model& m) {
  // Money and tokens: a subscription or a local model has tokens and no price, and "$0.0000" would call it free (ADR 0090).
  struct Spent {
    double usd = 0;
    std::int64_t tokens = 0;
    void add(const analysis::RunRow& r) {
      usd += r.cost_usd;
      tokens += r.input_tokens + r.output_tokens + r.cache_write_tokens + r.cache_read_tokens;
    }
    [[nodiscard]] std::string text() const {
      const auto count = models::short_count(tokens);
      return usd > 0 ? fmt::format("${:.4f}  {}", usd, count) : count;
    }
  };
  double total = 0;
  std::int64_t in = 0, cr = 0, cw = 0, made = 0;
  std::size_t n = 0, no_price = 0;
  int hidden = 0;
  std::map<std::string, Spent> by_block, by_model, by_ticket;
  for (const auto& r : m.runs) {
    if (cleared_.hides(r)) {
      ++hidden;
      continue;
    }
    ++n;
    total += r.cost_usd;
    in += r.input_tokens;
    cr += r.cache_read_tokens;
    cw += r.cache_write_tokens;
    made += r.output_tokens;
    no_price += models::unpriced(r) ? 1 : 0;
    by_block[r.block].add(r);
    by_model[r.model].add(r);
    if (!r.ticket.empty()) by_ticket[r.ticket].add(r);
  }
  if (n == 0 && hidden == 0) {
    (void)ui::empty_state(Icon::Coins, tr("Nothing spent yet"));
    return;
  }
  double share = in + cr + cw > 0 ? 100.0 * static_cast<double>(cr) / static_cast<double>(in + cr + cw) : 0.0;
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("${:.4f}, runs: {}, tokens: {} read ({:.1f}% from the cache), {} written")), total, n,
                                     models::short_count(in + cr + cw), share, models::short_count(made))
                             .c_str());
  panel_actions(
      "costs", static_cast<int>(n), hidden,
      [&] {
        cleared_.clear_all_runs(base::unix_now());
        cleared_changed();
      },
      [&] {
        cleared_.restore_runs();
        cleared_changed();
      });
  if (no_price > 0) {
    ImGui::PushTextWrapPos(0.0f);
    ui::muted("%s", fmt::format(fmt::runtime(tr("Runs without a known price: {} (a subscription or a local model). Their tokens are counted, their money is "
                                                "not; a price goes into [prices] of karkas.toml.")),
                                no_price)
                        .c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();
  // Side by side, or one under another where the names of the models would not fit beside their sums.
  const bool beside = ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * 38;
  if (ImGui::BeginTable("costs", beside ? 3 : 1, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
    for (const auto& [name, v] : {std::pair{"by block", &by_block}, std::pair{"by model", &by_model}, std::pair{"by ticket", &by_ticket}}) {
      ImGui::TableNextColumn();
      ui::panel_title(tr(name));
      for (const auto& [k, c] : *v) {
        ui::name_value(k, c.text());
      }
    }
    ImGui::EndTable();
  }
}

// --- drift ------------------------------------------------------------------------------------

void Ui::bottom_drift(const Model& m) {
  // Drift is the state of the code now (recomputed on every change): it cannot be cleared,
  // only fixed.
  if (m.snap->drift.empty()) (void)ui::empty_state(Icon::CheckCircle, notes_ ? tr("Every link leads somewhere") : tr("The schema and the code agree"));
  for (std::size_t i = 0; i < m.snap->drift.size(); ++i) {
    const auto& d = m.snap->drift[i];
    bool err = d.severity == "E";
    ImGui::PushID(static_cast<int>(i));
    ImGui::TextColored(err ? theme::col(theme::kRed) : theme::col(theme::kOrange), "%s", icon(err ? Icon::Error : Icon::Warning));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", d.code.c_str());
    ImGui::SameLine();
    // Where it is stays readable: the message gives way first, then the folders of the file.
    const std::string where = d.file.empty() ? std::string() : d.line > 0 ? fmt::format("{}:{}", d.file, d.line) : d.file;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float room = ImGui::GetContentRegionAvail().x;
    auto width = [](const std::string& t) { return ImGui::CalcTextSize(t.c_str()).x; };
    const float link_w = where.empty() ? 0.0f : std::min(width(where), std::max(room * 0.45f, room - width(d.message) - gap * 2 - width(d.block))) + gap;
    const float block_w = d.block.empty() ? 0.0f : std::min(width(d.block), room * 0.25f) + gap;
    const std::string message = ui::ellipsize(d.message, room - link_w - block_w);
    ImGui::TextUnformatted(message.c_str());
    if (message != d.message && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", d.message.c_str());
    if (!d.block.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", ui::ellipsize(d.block, block_w - gap).c_str());
    }
    if (!where.empty()) {
      ImGui::SameLine();
      const std::string shown = ui::ellipsize_path(where, link_w - gap);
      if (ImGui::TextLink((shown + "###where").c_str())) open_file_tab(d.file, d.line);
      if (shown != where && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", where.c_str());
    }
    ImGui::PopID();
  }
}

}  // namespace kk::gui
