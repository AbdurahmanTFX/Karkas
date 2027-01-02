#include "kk/gui/header.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/canvas.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/editor_panel.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/palette.hpp"
#include "kk/gui/picker.hpp"
#include "kk/gui/run_panel.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/terminal_panel.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/toolbar.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/own_agents.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

void Header::windows_menu() {
  auto item = [&](Icon ic, const char* label, bool* v) {
    if (ImGui::MenuItem(with_icon(ic, label).c_str(), nullptr, v)) s_.settings_changed();
  };
  item(Icon::PanelLeft, tr("Side bar"), &s_.settings.show_side);
  item(Icon::PanelRight, tr("Inspector"), &s_.settings.show_inspector);
  item(Icon::PanelBottom, tr("Bottom panel"), &s_.settings.show_bottom);
  if (ImGui::BeginMenu(with_icon(Icon::Layers, tr("Bottom panel tabs")).c_str(), s_.settings.show_bottom)) {
    for (const auto& [key, label, ic] : {std::tuple{"tickets", "Tickets", Icon::Ticket}, std::tuple{"agents", "Agents", Icon::Agent},
                                         std::tuple{"build", "Build & tests", Icon::Hammer}, std::tuple{"costs", "Costs", Icon::Coins},
                                         std::tuple{"drift", "Drift", Icon::Wave}, std::tuple{"run", "Run", Icon::Play},
                                         std::tuple{"terminal", "Terminal", Icon::Terminal}}) {
      if (s_.tool && (std::string_view(key) == "agents" || std::string_view(key) == "costs")) continue;  // there are none
      bool on = tiles_.tab_visible(key);
      if (ImGui::MenuItem(with_icon(ic, tr(label)).c_str(), nullptr, &on)) tiles_.show_tab(key, on);
    }
    ImGui::EndMenu();
  }
  item(Icon::Changes, tr("Activity bar"), &s_.settings.show_activity);
  item(Icon::Dot, tr("Status bar"), &s_.settings.show_status);
  if (ImGui::MenuItem(with_icon(Icon::Chat, s_.talk_name()).c_str(), nullptr, s_.shown.chat)) {
    s_.shown.chat = !s_.shown.chat;
    s_.ask.chat_box = s_.shown.chat;
  }
  // Where each panel lives (ADR 0032): a tile of the layout, floating, or a window of the desktop.
  if (ImGui::BeginMenu(with_icon(Icon::Dock, tr("Where they stand")).c_str())) {
    const std::array<std::pair<Tile, const char*>, 10> tiles = {{{Tile::Side, "Side bar"},
                                                                {Tile::Inspector, "Inspector"},
                                                                {Tile::Chat, "Chat"},
                                                                {Tile::Tickets, "Tickets"},
                                                                {Tile::Agents, "Agents"},
                                                                {Tile::Build, "Build & tests"},
                                                                {Tile::Costs, "Costs"},
                                                                {Tile::Drift, "Drift"},
                                                                {Tile::Run, "Run"},
                                                                {Tile::Terminal, "Terminal"}}};
    for (const auto& [t, label] : tiles) {
      if (ImGui::BeginMenu(tr(label))) {
        tiles_.menu_items(t);
        ImGui::EndMenu();
      }
    }
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Undo, tr("Panels as at first")).c_str())) {
    s_.settings.os_windows.clear();
    s_.settings.floating.clear();
    s_.settings.show_side = s_.settings.show_inspector = s_.settings.show_bottom = true;
    s_.settings.show_activity = s_.settings.show_status = true;
    s_.settings.hidden_tabs.clear();
    s_.ask.reset_layout = true;
    s_.settings_changed();
  }
}

void Header::show_picker(bool create) { show_picker_for(create, s_.notes); }

void Header::window_keys(const Model* m) {
  run_.follow();
  for (const auto& k : keys::all()) {
    if (keys::pressed(k.action)) act(m, k.action);
  }
}

namespace {

// Of a ready block nothing is changed, built or asked (docs/adr/0111).
bool for_looking(keys::Action a) {
  using keys::Action;
  static constexpr std::array kThese = {Action::FindAnything,    Action::NewProject,   Action::OpenFolder, Action::StartPage, Action::NextProject,
                                        Action::PreviousProject, Action::CloseProject, Action::Settings,   Action::Reference, Action::Levels,
                                        Action::Fit,             Action::Up,           Action::SchemaOnly, Action::Explorer,  Action::Search,
                                        Action::Inspector};
  return std::ranges::find(kThese, a) != kThese.end();
}

}  // namespace

void Header::act(const Model* m, keys::Action a) {
  using keys::Action;
  if (s_.only_looks() && !for_looking(a)) return;
  const bool locked = s_.locked();  // as their buttons: nothing is changed on a locked schema (ADR 0045)
  const bool code = !s_.notes;
  switch (a) {
    case Action::FindAnything: open_palette(); break;
    case Action::NewProject: show_picker(true); break;
    case Action::OpenFolder: show_picker(); break;
    case Action::StartPage: s_.ask.project = fs::path(); break;
    case Action::NextProject: s_.ask.project_tab = State::Ask::Tab::Next; break;
    case Action::PreviousProject: s_.ask.project_tab = State::Ask::Tab::Previous; break;
    case Action::CloseProject: s_.ask.project_tab = State::Ask::Tab::Close; break;
    case Action::Settings: s_.toggle_settings(); break;
    case Action::Reference: show_guide(); break;
    case Action::SaveNote:
      if (s_.notes) editor_.save_notes(true);
      break;
    case Action::Add:
      if (locked) break;
      s_.ask.editor_tab = kSchemaTab;
      if (s_.notes) {
        s_.note_dialog.open = "add_note";
        s_.note_dialog.target = s_.req.scope;
        s_.note_dialog.title.clear();
        s_.note_dialog.focus = true;
      } else {
        design_.add_block_here();
      }
      break;
    case Action::Sketch:
      if (locked || !code) break;
      s_.ask.editor_tab = kSchemaTab;
      design_.set(!s_.design);
      break;
    case Action::Arrange:
      if (locked) break;
      s_.ask.editor_tab = kSchemaTab;
      s_.ask.arrange = true;
      break;
    case Action::Levels:
      if (m != nullptr) canvas_.set_all_levels(*m, !s_.req.all_levels);
      break;
    case Action::Undo:
      if (s_.designing()) {
        design_.undo();
      } else if (!locked && m != nullptr && m->can_undo) {
        s_.worker.undo();
      }
      break;
    case Action::Fit:
      s_.ask.editor_tab = kSchemaTab;
      s_.ask.fit_frames = 1;
      break;
    case Action::Up:
      if (!s_.at_top()) s_.enter(project::parent_id(s_.req.scope));
      break;
    case Action::SchemaOnly: s_.set_schema_only(!s_.shown.schema_only); break;  // ADR 0043
    case Action::Lock: canvas_.set_locked(!locked); break;
    case Action::Explorer: s_.side_view(SideView::Explorer); break;
    case Action::Search:
      s_.shown.side = SideView::Search;
      s_.settings.show_side = true;
      s_.ask.search_box = true;
      break;
    case Action::Changes: s_.side_view(SideView::Changes); break;
    case Action::Library: s_.side_view(SideView::Library); break;
    case Action::Chat:
      s_.shown.chat = !s_.shown.chat;
      s_.ask.chat_box = s_.shown.chat;
      break;
    case Action::Inspector:
      s_.settings.show_inspector = !s_.settings.show_inspector;
      s_.settings_changed();
      break;
    case Action::Bottom:
      s_.settings.show_bottom = !s_.settings.show_bottom;
      s_.settings_changed();
      break;
    case Action::Terminal:
      if (!s_.notes) terminal_.open();
      break;
    // Notes are not built or run (ADR 0038).
    case Action::Run:
      if (code) run_.start(true);
      break;
    case Action::RunOnly:
      if (code) run_.start(false);
      break;
    case Action::Stop:
      if (code) run_.stop();
      break;
    case Action::Tests:
      if (!code) break;
      s_.run_command("/test");
      if (s_.tool) s_.ask.bottom_tab = "build";  // what it says stands there
      break;
    case Action::Check:
      if (!code) break;
      if (!s_.tool) s_.run_command("/check");
      else {
        s_.worker.check_done(find_karkas_cli());
        s_.shown.chat = s_.ask.chat_window = true;
      }
      break;
    case Action::Tickets:
      if (code && !s_.tool) s_.run_command("/ticket run-ready");
      break;
    case Action::Live:
      if (code && !s_.tool) s_.open_live("");
      break;
    case Action::Count: break;
  }
}

// --- the menus and the header ------------------------------------------------------------------------

void Header::file_menu() {
  if (!ImGui::BeginMenu("Karkas")) return;
  if (ImGui::MenuItem(with_icon(Icon::Plus, tr("New project")).c_str())) show_picker(true);
  if (ImGui::MenuItem(with_icon(Icon::FolderOpen, tr("Open folder")).c_str())) show_picker();
  if (ImGui::BeginMenu(with_icon(Icon::Clock, tr("Recent projects")).c_str(), s_.settings.recent.size() > 1)) {
    for (const auto& r : s_.settings.recent) {
      const fs::path p(r);
      if (p == s_.root || !is_project_dir(p)) continue;
      if (ImGui::MenuItem(with_icon(Icon::Folder, p.filename().string()).c_str())) s_.ask.project = p;
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", r.c_str());
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(with_icon(Icon::Home, tr("Start page")).c_str())) s_.ask.project = fs::path();
  if (ImGui::MenuItem(with_icon(Icon::Close, tr("Close the project")).c_str())) s_.ask.project_tab = State::Ask::Tab::Close;
  ImGui::Separator();
  mode_items();
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Gear, tr("Settings")).c_str())) s_.open_settings(false);
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Close, tr("Quit")).c_str())) s_.ask.quit = true;
  ImGui::EndMenu();
}

// The project: what it is, how it is built, run and tested, and its AI (ADR 0082). The pages of the project window.
void Header::project_menu(const Model* m) {
  (void)m;
  if (s_.only_looks() || !ImGui::BeginMenu(tr("Project"), !s_.root.empty())) return;
  auto page = [&](Icon ic, const char* name, SettingsPage p) {
    if (ImGui::MenuItem(with_icon(ic, tr(name)).c_str(), nullptr, s_.shown.settings && s_.shown.page == p)) s_.open_settings(true, p);
  };
  page(Icon::Info, "About the project", SettingsPage::ProjectAbout);
  if (!s_.notes) page(Icon::Hammer, "Build, run and tests", SettingsPage::ProjectBuild);
  ImGui::Separator();
  page(Icon::Link, "AI connections", SettingsPage::AiConnect);
  if (!s_.notes || !s_.tool) page(Icon::Layers, "Who works where", SettingsPage::AiWho);
  if (project::own_agents_on()) page(Icon::Agent, "MCP", SettingsPage::AiMcp);
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Card, tr("Open project.ksl")).c_str())) s_.open_file("project.ksl");
  if (ImGui::MenuItem(with_icon(Icon::Sliders, tr("Open karkas.toml")).c_str())) s_.open_file("karkas.toml");
  if (ImGui::MenuItem(with_icon(Icon::Folder, tr("Show project folder")).c_str())) s_.worker.open_folder("");
  ImGui::Separator();
  // Of the block when only that is open as a project (docs/adr/0111, 0115).
  if (ImGui::MenuItem(with_icon(Icon::Archive, tr("Export to zip...")).c_str())) s_.ask.zip = s_.seen.block;
  if (!s_.notes && ImGui::MenuItem(with_icon(Icon::Send, tr("Send to the Karkas library...")).c_str())) s_.ask.send = s_.seen.block;
  ImGui::EndMenu();
}

void Header::view_menu(const Model* m) {
  if (!ImGui::BeginMenu(tr("View"))) return;
  if (ImGui::MenuItem(with_icon(Icon::Focus, tr("Schema only")).c_str(), nullptr, s_.shown.schema_only.has_value())) s_.set_schema_only(!s_.shown.schema_only);
  if (ImGui::MenuItem(with_icon(Icon::Fit, tr("Fit to view")).c_str())) {
    s_.ask.fit_frames = 1;
    s_.ask.editor_tab = kSchemaTab;
  }
  if (ImGui::MenuItem(with_icon(Icon::ArrowUp, tr("Up one level")).c_str(), nullptr, false, !s_.at_top())) s_.enter(project::parent_id(s_.req.scope));
  if (ImGui::MenuItem(with_icon(Icon::Home, tr("Project root")).c_str(), nullptr, false, !s_.at_top())) s_.enter("");
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Layers, tr("All levels")).c_str(), nullptr, s_.req.all_levels, m != nullptr)) canvas_.set_all_levels(*m, !s_.req.all_levels);
  toolbar_.view_items();
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Lock, tr("Lock the schema")).c_str(), nullptr, s_.locked(), !s_.only_looks())) canvas_.set_locked(!s_.settings.schema_locked);
  ImGui::EndMenu();
}

void Header::draw(const Model* m) {
  window_keys(m);
  if (picker_) {
    if (auto chosen = picker_->draw(&picker_open_)) {
      s_.ask.project = *chosen;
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
      windows_menu();
      ImGui::EndMenu();
    }
    if (!s_.only_looks()) run_.menu(m);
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
    if (!s_.bare(m) && !s_.only_looks()) right = run_.draw_buttons(m, right, y) - 4;
    right -= ui::icon_button_width(Icon::Search, nullptr);
    ImGui::SetCursorScreenPos(ImVec2(right, y));
    if (ui::icon_button("find", Icon::Search, tr("Search"))) open_palette();
    ImGui::EndMainMenuBar();
  }
  draw_palette(m);
  if (auto block = std::exchange(s_.ask.zip, std::nullopt)) leaving_.open_zip(std::move(*block));
  if (const auto block = std::exchange(s_.ask.send, std::nullopt)) leaving_.open_sending(*block);
  leaving_.draw();
}

void Header::show_guide() { s_.open_settings(false, SettingsPage::Guide); }

// --- the search of everything ----------------------------------------------------------------------------------------------

void Header::open_palette() {
  palette_open_ = true;
  palette_text_.clear();
  palette_at_ = 0;
}

void Header::collect_palette(const Model* m) {
  using Kind = PaletteItem::Kind;
  palette_items_.clear();
  auto command = [&](keys::Action a, const char* text = nullptr) {
    if (s_.only_looks() && !for_looking(a)) return;
    const auto& k = keys::info(a);
    palette_items_.push_back({Kind::Command, text != nullptr ? text : tr(k.name), "", static_cast<int>(k.icon), k.id});
  };
  using keys::Action;
  if (!s_.notes) {
    command(Action::Run);
    if (s_.run.busy()) command(Action::Stop);
    command(Action::Tests);
    command(Action::Check);
    command(Action::Add);
  } else {
    command(Action::Add, tr("New note"));
  }
  command(Action::Chat, s_.tool ? tr("Show the task") : tr("Write in the chat"));
  if (s_.designing() ? design_.can_undo() : (m != nullptr && m->can_undo)) command(Action::Undo);
  for (auto a : {Action::Arrange, Action::Levels, Action::Fit, Action::SchemaOnly}) command(a);
  command(Action::Lock, s_.settings.schema_locked ? tr("Unlock the schema") : nullptr);
  if (!s_.notes) {
    if (!s_.tool) {
      command(Action::Tickets);
      command(Action::Live);
    }
    command(Action::Terminal);
  }
  for (auto a : {Action::NewProject, Action::OpenFolder, Action::StartPage, Action::Settings}) command(a);
  if (!s_.only_looks()) palette_items_.push_back({Kind::Command, tr("AI settings"), "", static_cast<int>(Icon::Chip), "ai"});
  command(Action::Reference);
  if (m != nullptr) {
    for (const auto& b : m->snap->blocks) {
      if (!s_.within(b.id)) continue;
      const bool group = b.kind == "group";
      palette_items_.push_back({s_.notes && !group ? Kind::Note : Kind::Block, s_.notes ? book_.title(*m, b.id) : b.id, s_.notes ? std::string() : b.purpose,
                                static_cast<int>(s_.notes && !group ? Icon::File : kind_icon(b.kind)), b.id});
    }
    for (const auto& p : m->snap->ports) {
      if (p.dir == "fn" && s_.within(p.block)) palette_items_.push_back({Kind::Function, p.name, p.block, static_cast<int>(Icon::Code), p.block});
    }
  }
  for (const auto& r : s_.settings.recent) {
    if (fs::path(r) != s_.root && is_project_dir(r)) {
      palette_items_.push_back({Kind::Project, fs::path(r).filename().string(), r, static_cast<int>(Icon::FolderOpen), r});
    }
  }
}

void Header::run_palette_item(const Model* m, const PaletteItem& it) {
  using Kind = PaletteItem::Kind;
  if (it.kind == Kind::Project) {
    s_.ask.project = fs::path(it.target);
    return;
  }
  if (it.kind != Kind::Command) {
    if (m == nullptr) return;
    s_.go_to(*m, it.target);
    if (it.kind == Kind::Note) book_.open(*m, it.target);
    return;
  }
  if (it.target == "ai") {
    ai_.open_pages();
  } else if (auto a = keys::find(it.target)) {
    // Asked for by name it is shown; only its keys hide it again.
    if (*a == keys::Action::Chat) {
      s_.shown.chat = s_.ask.chat_box = s_.ask.chat_window = true;
    } else if (*a == keys::Action::Settings) {
      s_.open_settings(false);
    } else {
      act(m, *a);
    }
  }
}

void Header::draw_palette(const Model* m) {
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
  if (ui::search_box("##palette_text", &palette_text_, s_.notes ? tr("Notes and commands") : tr("Blocks, functions, commands"), w - pad * 2, opening)) {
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

// --- the two workspaces --------------------------------------------------------------------------

void Header::mode_items() {
  if (ImGui::MenuItem(with_icon(Icon::Code, tr("Programming")).c_str(), nullptr, !s_.notes && !s_.root.empty())) switch_mode(false);
  if (ImGui::MenuItem(with_icon(Icon::Pencil, tr("Notes")).c_str(), nullptr, s_.notes)) switch_mode(true);
}

void Header::show_picker_for(bool create, bool notes) {
  picker_ = std::make_unique<ProjectPicker>(s_.root.empty() ? std::filesystem::path() : s_.root.parent_path(),
                                            create ? PickerMode::Create : PickerMode::Open, notes ? PickerKind::Notes : PickerKind::Code);
  picker_open_ = true;
}

void Header::switch_mode(bool notes) {
  if (notes == s_.notes && !s_.root.empty()) return;
  // The last project of that workspace; none yet: its picker (Create when it has no project at all).
  const std::string& last = notes ? s_.settings.last_notes : s_.settings.last_code;
  if (!last.empty() && fs::path(last) != s_.root && is_project_dir(last) && is_notes_project_dir(last) == notes) {
    s_.ask.project = fs::path(last);
    return;
  }
  bool any = false;
  for (const auto& r : s_.settings.recent) any = any || (is_project_dir(r) && is_notes_project_dir(r) == notes);
  show_picker_for(!any, notes);
}

}  // namespace kk::gui
