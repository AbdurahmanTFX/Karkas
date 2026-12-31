#include "kk/gui/state.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include "kk/gui/chat.hpp"
#include "kk/gui/cleared.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

State::State(Worker& w, GuiSettings& s, bool persist, std::filesystem::path project, std::function<void()> wake_window, Seen what)
    : worker(w), settings(s), root(std::move(project)), wake(std::move(wake_window)), seen(std::move(what)), notes(is_notes_project_dir(root)),
      cleared(load_cleared(root)), chat(root, find_karkas_cli(), wake), run(root, find_karkas_cli(), wake), feed(root / ".karkas" / "runs"),
      persist_(persist) {
  set_notes_kinds(notes);  // the words of the interface follow the mode (ADR 0038)
  chat.set_notes(notes);  // a message is a request to the notes assistant (ADR 0039)
  req.block_scale = settings.block_scale;
  req.scope = seen.block;
  req.selected = only_looks() ? seen.library : seen.block;
  if (only_looks()) worker.only_look();
}

State::~State() {
  alive->store(false);
  set_schema_only(false);  // the next project opens with the panels as they were
}

// --- what may be done here ---------------------------------------------------------------------

bool State::within(const std::string& id) const { return seen.block.empty() || id == seen.block || id.starts_with(seen.block + "."); }

// --- going around -------------------------------------------------------------------------------

void State::enter(const std::string& to) {
  const std::string scope = to != "root" && within(to) ? to : seen.block;  // not above the block the tab is of
  req.scope = scope;
  shown.layout.clear();
  lit.pinned.clear();
  req.expanded.clear();
  req.all_levels = false;
  // Nothing chosen on the new level yet: the selection is the block the level shows, at the top the
  // whole project (callers that open a level to show a block select it after this).
  select(req.scope);
}

void State::open_alone(const std::string& block) { ask.tab = Ask::Another{.root = root, .seen = {.block = block, .library = "", .variant = ""}}; }

void State::go_to(const Model& m, const std::string& id) {
  const auto* b = m.snap->block(id);
  if (b == nullptr) return;
  if (!within(id)) return select(id);  // a neighbour of the block the tab is of: its card says what it is
  if (b->kind == "group") {
    enter(id);
  } else {
    enter(project::parent_id(id));
  }
  select(id);
  ask.editor_tab = kSchemaTab;
}

bool State::is_picked(const std::string& id) const { return std::find(lit.picked.begin(), lit.picked.end(), id) != lit.picked.end(); }

void State::pick(const std::string& id) {
  if (id.empty() || is_picked(id)) return;
  lit.picked.push_back(id);
  select(id);
}

void State::open_file(const std::string& file, int line) {
  if (std::find(shown.files.begin(), shown.files.end(), file) == shown.files.end()) shown.files.push_back(file);
  ask.editor_tab = file;
  req.open_file = file;
  if (line > 0) {
    ask.code_file = file;
    ask.code_line = line;
  }
}

void State::side_view(SideView v) {
  if (v == SideView::Library && notes) return;  // nothing is built there
  if (shown.side == v && settings.show_side) {
    settings.show_side = false;  // a second time hides the side bar, like an IDE
    settings_changed();
    return;
  }
  if (v == SideView::Search && shown.side != v) ask.search_box = true;
  if (v == SideView::Library) ask.library_box = true;
  show_side(v);
}

void State::show_side(SideView v) {
  shown.side = v;
  if (!settings.show_side) {
    settings.show_side = true;
    settings_changed();
  }
}

void State::open_library() {
  shown.library = true;
  ask.editor_tab = kLibraryTab;
}

bool State::library_shown() const { return (settings.show_side && shown.side == SideView::Library) || (shown.library && shown.tab == kLibraryTab); }

void State::close_library() {
  shown.library = false;
  if (shown.tab == kLibraryTab) ask.editor_tab = kSchemaTab;
}

void State::open_settings(bool project, std::optional<SettingsPage> page) {
  shown.settings = true;
  shown.page = page.value_or(project ? shown.project_page : shown.program_page);
  if (project) ask.project_info = true;  // the card or karkas.toml may have changed since
}

void State::toggle_settings() {
  if (shown.settings && !project_page(shown.page)) {
    shown.settings = false;
  } else {
    open_settings(false);
  }
}

void State::set_schema_only(bool on) {
  if (on == shown.schema_only.has_value()) return;
  if (on) {
    shown.schema_only = SchemaOnly{settings.show_side, settings.show_inspector, settings.show_bottom, settings.show_activity,
                                   settings.show_status, shown.chat};
    settings.show_side = false;
    settings.show_inspector = false;
    settings.show_bottom = false;
    settings.show_activity = false;
    settings.show_status = false;
    shown.chat = false;
    ask.editor_tab = kSchemaTab;
  } else {
    settings.show_side = shown.schema_only->side;
    settings.show_inspector = shown.schema_only->inspector;
    settings.show_bottom = shown.schema_only->bottom;
    settings.show_activity = shown.schema_only->activity;
    settings.show_status = shown.schema_only->status;
    shown.chat = shown.schema_only->chat;
    shown.schema_only.reset();
  }
  ask.fit_frames = 4;  // the schema fitted to its new size
}

// --- the chat -------------------------------------------------------------------------------------

void State::ask_about(ChatScope scope) {
  if (tool) {
    auto text = std::exchange(ask.chat_text, {});
    if (text.empty()) text = scope.kind == ChatScope::Kind::Block ? fmt::format(fmt::runtime(tr("In the block {}: ")), scope.id) : scope.id + ": ";
    return hand_over(text);
  }
  chat_scope = std::move(scope);
  shown.chat = true;
  ask.chat_box = true;
  ask.chat_window = true;
}

void State::hand_over(const std::string& text) {
  ImGui::SetClipboardText(text.c_str());
  worker.say(tr("Copied: paste it into the chat of your AI"));
}

const char* State::talk_name() const { return tool ? tr("Task") : notes ? tr("Notes assistant") : tr("Chat"); }

void State::run_command(const std::string& command) {
  shown.chat = true;
  ask.chat_window = true;
  (void)chat.send(command);
}

void State::open_live(const std::string& journal) {
  shown.chat = true;
  ask.chat_tab = 1;
  ask.chat_window = true;
  live = {.journal = journal, .follow = journal.empty(), .seen = 0};
}

bool State::bare(const Model* m) const { return m != nullptr && m->snap->blocks.empty() && !design && shown.files.empty(); }

bool State::conversation(const Model* m) const { return m != nullptr && m->snap->blocks.empty() && !design && shown.tab == kSchemaTab; }

// --- settings -------------------------------------------------------------------------------------

void State::settings_changed() {
  set_lang(settings.lang);
  ImGui::GetIO().FontGlobalScale = settings.ui_scale;
  req.block_scale = settings.block_scale;
  if (!persist_) return;
  if (shown.schema_only) {  // the panels hidden for the moment are saved as they will come back
    GuiSettings s = settings;
    s.show_side = shown.schema_only->side;
    s.show_inspector = shown.schema_only->inspector;
    s.show_bottom = shown.schema_only->bottom;
    s.show_activity = shown.schema_only->activity;
    s.show_status = shown.schema_only->status;
    save_settings(s);
  } else {
    save_settings(settings);
  }
}

void State::cleared_changed() { worker.save_cleared(cleared); }

}  // namespace kk::gui
