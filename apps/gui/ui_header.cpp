// The top of the window (docs/adr/0071): the menus, the search of everything and the program to run. What a key
// does in this window is here too (keys.hpp).
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

#include "anim.hpp"
#include "brand.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "keys.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "ui_common.hpp"
#include "widgets.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

void Ui::show_picker(bool create) { show_picker_for(create, notes_); }

void Ui::window_keys(const Model* m) {
  follow_run();
  for (const auto& k : keys::all()) {
    if (keys::pressed(k.action)) act(m, k.action);
  }
}

void Ui::act(const Model* m, keys::Action a) {
  using keys::Action;
  const bool locked = settings_.schema_locked;  // as their buttons: nothing is changed on a locked schema (ADR 0045)
  const bool code = !notes_;
  switch (a) {
    case Action::FindAnything: open_palette(); break;
    case Action::NewProject: show_picker(true); break;
    case Action::OpenFolder: show_picker(); break;
    case Action::StartPage: open_request_ = fs::path(); break;
    case Action::Settings: toggle_settings_window(); break;
    case Action::Reference: show_guide(); break;
    case Action::SaveNote:
      if (notes_) autosave_notes(true);
      break;
    case Action::Add:
      if (locked) break;
      select_tab_ = "#schema";
      if (notes_) {
        note_dialog_ = "add_note";
        note_target_ = req_.scope;
        note_title_buf_.clear();
        note_dialog_focus_ = true;
      } else {
        add_block_here();
      }
      break;
    case Action::Sketch:
      if (locked || !code) break;
      select_tab_ = "#schema";
      set_prototype(!proto_on_);
      break;
    case Action::Arrange:
      if (locked) break;
      select_tab_ = "#schema";
      arrange_request_ = true;
      break;
    case Action::Levels:
      if (m != nullptr) set_all_levels(*m, !req_.all_levels);
      break;
    case Action::Undo:
      if (designing()) {
        undo_sketch();
      } else if (!locked && m != nullptr && m->can_undo) {
        w_.undo();
      }
      break;
    case Action::Fit:
      select_tab_ = "#schema";
      navigate_ = 1;
      break;
    case Action::Up:
      if (!req_.scope.empty()) enter(core::parent_id(req_.scope));
      break;
    case Action::SchemaOnly: set_schema_only(!schema_only_); break;  // ADR 0043
    case Action::Lock: set_schema_locked(!locked); break;
    case Action::Explorer: side_view(SideView::Explorer); break;
    case Action::Search:
      side_ = SideView::Search;
      settings_.show_side = true;
      focus_search_ = true;
      break;
    case Action::Changes: side_view(SideView::Changes); break;
    case Action::Chat:
      show_chat_ = !show_chat_;
      chat_focus_ = show_chat_;
      break;
    case Action::Inspector:
      settings_.show_inspector = !settings_.show_inspector;
      settings_changed();
      break;
    case Action::Bottom:
      settings_.show_bottom = !settings_.show_bottom;
      settings_changed();
      break;
    case Action::Terminal:
      if (!notes_) open_terminal();
      break;
    // Notes are not built or run (ADR 0038).
    case Action::Run:
      if (code) start_run(true);
      break;
    case Action::RunOnly:
      if (code) start_run(false);
      break;
    case Action::Stop:
      if (code) stop_run();
      break;
    case Action::Tests:
      if (code) chat_command_now("/test");
      break;
    case Action::Check:
      if (code) chat_command_now("/check");
      break;
    case Action::Tickets:
      if (code) chat_command_now("/ticket run-ready");
      break;
    case Action::Live:
      if (code) open_live("");
      break;
    case Action::Count: break;
  }
}

// --- the menus and the header ------------------------------------------------------------------------

void Ui::file_menu() {
  if (!ImGui::BeginMenu(tr("File"))) return;
  if (ImGui::MenuItem(with_icon(Icon::Plus, tr("New project")).c_str())) show_picker(true);
  if (ImGui::MenuItem(with_icon(Icon::FolderOpen, tr("Open folder")).c_str())) show_picker();
  if (ImGui::BeginMenu(with_icon(Icon::Clock, tr("Recent projects")).c_str(), settings_.recent.size() > 1)) {
    for (const auto& r : settings_.recent) {
      const fs::path p(r);
      if (p == root_ || !is_project_dir(p)) continue;
      if (ImGui::MenuItem(with_icon(Icon::Folder, p.filename().string()).c_str())) open_request_ = p;
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", r.c_str());
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(with_icon(Icon::Home, tr("Start page")).c_str())) open_request_ = fs::path();
  ImGui::Separator();
  draw_mode_items();
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Gear, tr("Settings")).c_str())) open_settings_window(false);
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Close, tr("Quit")).c_str())) quit_ = true;
  ImGui::EndMenu();
}

// The project: what it is, how it is built, run and tested, and its AI (ADR 0082). The pages of the project window.
void Ui::project_menu(const Model* m) {
  (void)m;
  if (!ImGui::BeginMenu(tr("Project"), !root_.empty())) return;
  auto page = [&](Icon ic, const char* name, SettingsPage p) {
    if (ImGui::MenuItem(with_icon(ic, tr(name)).c_str(), nullptr, show_settings_ && settings_page_ == p)) open_settings_window(true, p);
  };
  page(Icon::Info, "About the project", SettingsPage::ProjectAbout);
  if (!notes_) page(Icon::Hammer, "Build, run and tests", SettingsPage::ProjectBuild);
  ImGui::Separator();
  page(Icon::Link, "AI connections", SettingsPage::AiConnect);
  page(Icon::Layers, "Who works where", SettingsPage::AiWho);
  page(Icon::Agent, "MCP", SettingsPage::AiMcp);
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Card, tr("Open project.ksl")).c_str())) open_file_tab("project.ksl");
  if (ImGui::MenuItem(with_icon(Icon::Sliders, tr("Open karkas.toml")).c_str())) open_file_tab("karkas.toml");
  if (ImGui::MenuItem(with_icon(Icon::Folder, tr("Show project folder")).c_str())) w_.open_folder("");
  ImGui::EndMenu();
}

void Ui::view_menu(const Model* m) {
  if (!ImGui::BeginMenu(tr("View"))) return;
  if (ImGui::MenuItem(with_icon(Icon::Focus, tr("Schema only")).c_str(), nullptr, schema_only_.has_value())) set_schema_only(!schema_only_);
  if (ImGui::MenuItem(with_icon(Icon::Fit, tr("Fit to view")).c_str())) {
    navigate_ = 1;
    select_tab_ = "#schema";
  }
  if (ImGui::MenuItem(with_icon(Icon::ArrowUp, tr("Up one level")).c_str(), nullptr, false, !req_.scope.empty())) enter(core::parent_id(req_.scope));
  if (ImGui::MenuItem(with_icon(Icon::Home, tr("Project root")).c_str(), nullptr, false, !req_.scope.empty())) enter("");
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Layers, tr("All levels")).c_str(), nullptr, req_.all_levels, m != nullptr)) set_all_levels(*m, !req_.all_levels);
  view_menu_items();
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Lock, tr("Lock the schema")).c_str(), nullptr, settings_.schema_locked)) set_schema_locked(!settings_.schema_locked);
  ImGui::EndMenu();
}

void Ui::draw_menu(const Model* m) {
  window_keys(m);
  if (picker_) {
    if (auto chosen = picker_->draw(&picker_open_)) {
      open_request_ = *chosen;
      picker_open_ = false;
    }
    if (!picker_open_) picker_.reset();
  }
  const float em = ImGui::GetFontSize();
  ImGui::PushStyleColor(ImGuiCol_MenuBarBg, theme::col(theme::kHeaderBg));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(em * 0.6f), std::round(em * 0.55f)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  const bool shown = ImGui::BeginMainMenuBar();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  if (shown) {
    file_menu();
    project_menu(m);
    view_menu(m);
    if (ImGui::BeginMenu(tr("Windows"))) {
      draw_windows_menu();
      ImGui::EndMenu();
    }
    run_menu(m);
    if (ImGui::BeginMenu(tr("Help"))) {
      if (ImGui::MenuItem(with_icon(Icon::Book, tr("Reference")).c_str())) show_guide();
      ImGui::EndMenu();
    }
    // At the right: the search and the program.
    const ImVec2 o = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(o.x, o.y + size.y - 1), ImVec2(o.x + size.x, o.y + size.y - 1), ImGui::GetColorU32(theme::col(theme::kBorder)));
    const float y = o.y + std::round((size.y - ImGui::GetFrameHeight()) * 0.5f);
    float right = o.x + size.x - em * 0.5f;
    // A project without blocks: there is nothing to run beside the chat.
    if (!chat_in_editor(m) || !open_files_.empty()) right = draw_run_buttons(m, right, y) - 4;
    right -= ui::icon_button_width(Icon::Search, nullptr);
    ImGui::SetCursorScreenPos(ImVec2(right, y));
    if (ui::icon_button("find", Icon::Search, tr("Search"))) open_palette();
    ImGui::EndMainMenuBar();
  }
  draw_palette(m);
}

void Ui::show_guide() { open_settings_window(false, SettingsPage::Guide); }

void Ui::open_settings_window(bool project, std::optional<SettingsPage> page) {
  show_settings_ = true;
  settings_page_ = page.value_or(project ? project_page_ : program_page_);
  if (project) project_info_read_ = false;  // read again: the card or karkas.toml may have changed since
}

void Ui::toggle_settings_window() {
  if (show_settings_ && !project_page(settings_page_)) {
    show_settings_ = false;
  } else {
    open_settings_window(false);
  }
}

// --- the search of everything ----------------------------------------------------------------------------------------------

void Ui::open_palette() {
  palette_open_ = true;
  palette_text_.clear();
  palette_at_ = 0;
}

void Ui::collect_palette(const Model* m) {
  using Kind = PaletteItem::Kind;
  palette_items_.clear();
  auto command = [&](keys::Action a, const char* text = nullptr) {
    const auto& k = keys::info(a);
    palette_items_.push_back({Kind::Command, text != nullptr ? text : tr(k.name), "", static_cast<int>(k.icon), k.id});
  };
  using keys::Action;
  if (!notes_) {
    command(Action::Run);
    if (run_ && run_->busy()) command(Action::Stop);
    command(Action::Tests);
    command(Action::Check);
    command(Action::Add);
  } else {
    command(Action::Add, tr("New note"));
  }
  command(Action::Chat, tr("Write in the chat"));
  if (designing() ? !sketch_undo_.empty() : (m != nullptr && m->can_undo)) command(Action::Undo);
  for (auto a : {Action::Arrange, Action::Levels, Action::Fit, Action::SchemaOnly}) command(a);
  command(Action::Lock, settings_.schema_locked ? tr("Unlock the schema") : nullptr);
  if (!notes_) {
    command(Action::Tickets);
    command(Action::Live);
    command(Action::Terminal);
  }
  for (auto a : {Action::NewProject, Action::OpenFolder, Action::StartPage, Action::Settings}) command(a);
  palette_items_.push_back({Kind::Command, tr("AI settings"), "", static_cast<int>(Icon::Chip), "ai"});
  command(Action::Reference);
  if (m != nullptr) {
    for (const auto& b : m->snap->blocks) {
      const bool group = b.kind == "group";
      palette_items_.push_back({notes_ && !group ? Kind::Note : Kind::Block, notes_ ? block_title(*m, b.id) : b.id, notes_ ? std::string() : b.purpose,
                                static_cast<int>(notes_ && !group ? Icon::File : kind_icon(b.kind)), b.id});
    }
    for (const auto& p : m->snap->ports) {
      if (p.dir == "fn") palette_items_.push_back({Kind::Function, p.name, p.block, static_cast<int>(Icon::Code), p.block});
    }
  }
  for (const auto& r : settings_.recent) {
    if (fs::path(r) != root_ && is_project_dir(r)) {
      palette_items_.push_back({Kind::Project, fs::path(r).filename().string(), r, static_cast<int>(Icon::FolderOpen), r});
    }
  }
}

void Ui::run_palette_item(const Model* m, const PaletteItem& it) {
  using Kind = PaletteItem::Kind;
  if (it.kind == Kind::Project) {
    open_request_ = fs::path(it.target);
    return;
  }
  if (it.kind != Kind::Command) {
    if (m == nullptr) return;
    go_to(*m, it.target);
    if (it.kind == Kind::Note) open_note(*m, it.target);
    return;
  }
  if (it.target == "ai") {
    open_ai_settings();
  } else if (auto a = keys::find(it.target)) {
    // Asked for by name it is shown; only its keys hide it again.
    if (*a == keys::Action::Chat) {
      show_chat_ = chat_focus_ = chat_window_focus_ = true;
    } else if (*a == keys::Action::Settings) {
      open_settings_window(false);
    } else {
      act(m, *a);
    }
  }
}

void Ui::draw_palette(const Model* m) {
  const char* popup = "###palette";
  const bool opening = std::exchange(palette_open_, false);
  if (opening) {
    collect_palette(m);
    ImGui::OpenPopup(popup);
  }
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float em = ImGui::GetFontSize();
  const float w = std::min(em * 46, vp->Size.x - em * 2);
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + std::round((vp->Size.x - w) * 0.5f), vp->Pos.y + std::round(em * 0.35f)));
  const float pad = std::round(em * 0.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 10.0f);
  ImGui::PushStyleColor(ImGuiCol_Border, theme::col(theme::kBorderStrong));
  const bool open = ImGui::BeginPopup(popup, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  if (!open) return;
  if (ui::search_box("##palette_text", &palette_text_, notes_ ? tr("Notes and commands") : tr("Blocks, functions, commands"), w - pad * 2, opening)) {
    palette_at_ = 0;
  }
  const auto found = palette_find(palette_text_, palette_items_, 60);
  const int last = static_cast<int>(found.size()) - 1;
  bool moved = false;
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) palette_at_++, moved = true;
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) palette_at_--, moved = true;
  palette_at_ = last < 0 ? 0 : (palette_at_ + last + 1) % (last + 1);
  const PaletteItem* go = nullptr;
  if (last >= 0 && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))) go = &palette_items_[found[static_cast<std::size_t>(palette_at_)]];
  ImGui::Dummy(ImVec2(1, pad * 0.4f));
  const float rh = std::round(em * 2.2f);
  const float list_h = std::min({rh * static_cast<float>(std::max(1, last + 1)), rh * 11, vp->Size.y - em * 6});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::BeginChild("list", ImVec2(w - pad * 2, list_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
  auto* dl = ImGui::GetWindowDrawList();
  if (last < 0) {
    ImGui::SetCursorPos(ImVec2(em * 0.9f, (rh - em) * 0.5f));
    ui::muted("%s", tr("Nothing found"));
  }
  for (int i = 0; i <= last; ++i) {
    const auto& it = palette_items_[found[static_cast<std::size_t>(i)]];
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const ImVec2 b(a.x + ImGui::GetContentRegionAvail().x, a.y + rh);
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("row", ImVec2(b.x - a.x, rh))) go = &it;
    if (ImGui::IsItemHovered() && (ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0)) palette_at_ = i;
    ImGui::PopID();
    if (moved && i == palette_at_) ImGui::SetScrollHereY(0.5f);
    if (!ImGui::IsRectVisible(a, b)) continue;
    const bool on = i == palette_at_;
    if (on) dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kSelected)), 6.0f);
    const float y = a.y + (rh - em) * 0.5f;
    dl->AddText(ImVec2(a.x + em * 0.8f, y), ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kTextMuted)), icon(static_cast<Icon>(it.icon)));
    const float tx = a.x + em * 2.5f;
    const float room = b.x - tx - em;
    const std::string text = ui::ellipsize(it.text, it.detail.empty() ? room : room * 0.55f);
    dl->AddText(ImVec2(tx, y), ImGui::GetColorU32(theme::col(theme::kText)), text.c_str());
    if (!it.detail.empty()) {
      const float dx = tx + ImGui::CalcTextSize(text.c_str()).x + em;
      const std::string detail = it.kind == PaletteItem::Kind::Project ? ui::ellipsize_path(it.detail, b.x - dx - em) : ui::ellipsize(it.detail, b.x - dx - em);
      dl->AddText(ImVec2(dx, y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), detail.c_str());
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  if (go != nullptr) {
    ImGui::CloseCurrentPopup();
    run_palette_item(m, *go);
  }
  ImGui::EndPopup();
}

}  // namespace kk::gui
