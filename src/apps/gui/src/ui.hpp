#pragma once
// karkas-gui window (14.4), laid out like an IDE: activity bar, side bar (explorer, search,
// schema changes, settings), editor with tabs (the schema of the current level and opened
// code files), inspector, bottom panel (tickets, agents, build & tests, costs, drift) and a
// status bar; plus the edit dialogs (14.6). ui_shell.cpp holds the shell, ui.cpp the schema.
#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "chat.hpp"
#include "chat_view.hpp"
#include "feed.hpp"
#include "history.hpp"
#include "images.hpp"
#include "cleared.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/base/markdown.hpp"
#include "kk/layout/layout.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/config.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/remarks.hpp"
#include "markdown_view.hpp"
#include "keys.hpp"
#include "palette.hpp"
#include "picker.hpp"
#include "project_info.hpp"
#include "run.hpp"
#include "selectable.hpp"
#include "settings.hpp"
#include "ui_common.hpp"
#include "worker.hpp"
#include "wrap_input.hpp"

namespace ax::NodeEditor {
struct EditorContext;
}  // namespace ax::NodeEditor

namespace kk::gui {
// Fits the blocks of `editor` into the screen part [free_min, free_max] of its canvas
// [view_min, view_max] (panels cover the rest), zooming in at most to `max_zoom` (canvas_fit.cpp).
void fit_canvas(ax::NodeEditor::EditorContext* editor, ImVec2 view_min, ImVec2 view_max, ImVec2 free_min, ImVec2 free_max, float max_zoom);
// Locked: blocks of `editor` are not dragged and its points do not start new links; selecting and
// moving the view stay (canvas_fit.cpp, ADR 0045).
void lock_canvas(ax::NodeEditor::EditorContext* editor, bool locked);
// Forgets what the schema canvas keeps between frames (another project is opened).
void reset_canvas_caches();
}  // namespace kk::gui

class TextEditor;
namespace kk::gui {
// The text of an editor as it is: TextEditor::GetText() puts a '\n' after the last line too, and a note
// saved with it would grow a blank line at each save.
std::string editor_text(const TextEditor& ed);
}  // namespace kk::gui

namespace kk::gui {
// What the prototype check needs of the index snapshot (ui_prototype.cpp, ADR 0035).
agents::SchemaShape snapshot_shape(const analysis::Snapshot& snap);
}  // namespace kk::gui

namespace kk::gui {

// One link of the schema, by value (the snapshot may change while a menu is open).
struct LinkDesc {
  std::string kind, src_block, src_port, dst_block, dst_port;
};

class Ui {
 public:
  // `persist`: save settings changes to ~/.config/karkas/gui.json; `wake` redraws the window
  // from another thread (the orchestrator chat).
  Ui(Worker& w, GuiSettings& settings, bool persist, std::function<void()> wake = {});
  ~Ui();
  Ui(const Ui&) = delete;
  Ui& operator=(const Ui&) = delete;

  // Draws one frame from the latest model; returns true while animations need frames.
  bool draw(const std::shared_ptr<const Model>& m, bool first_frame);
  Request& request() { return req_; }
  [[nodiscard]] bool quit_requested() const { return quit_; }
  void open_settings() { open_settings_window(false); }
  void open_project_settings() { open_settings_window(true); }  // the project window (headless checks: --project-settings)
  void open_prototype() { set_prototype(true); }  // prototype mode (headless checks: --prototype)
  void open_chat() {
    show_chat_ = true;
    chat_focus_ = true;
  }
  // A project chosen in "Open project" (main switches to it); empty when none.
  std::optional<std::filesystem::path> take_open_request() { return std::exchange(open_request_, std::nullopt); }
  void set_project_root(std::filesystem::path root);

 private:
  // One window, two sets of pages (ADR 0082): the program's (Look .. Guide) and the project's (ProjectAbout .. AiMcp).
  enum class SettingsPage { Look, Schema, Keys, AiConnect, AiWho, AiMcp, Guide, ProjectAbout, ProjectBuild };
  [[nodiscard]] static bool project_page(SettingsPage p) {
    return p == SettingsPage::ProjectAbout || p == SettingsPage::ProjectBuild || p == SettingsPage::AiConnect || p == SettingsPage::AiWho ||
           p == SettingsPage::AiMcp;
  }
  enum class SideView { Explorer, Search, Changes, Settings, Chat };

  // shell (ui_shell.cpp)
  // The top of the window (ui_header.cpp, ADR 0071): the menus, the search, the run button.
  void draw_menu(const Model* m);
  void file_menu();
  void project_menu(const Model* m);  // the menu "Project" (ADR 0082)
  void view_menu(const Model* m);
  void show_guide();  // the reference, in the settings window
  void view_menu_items();  // what the schema shows and how: the menu "View" and the toolbar
  void window_keys(const Model* m);
  void act(const Model* m, keys::Action a);  // what a key or a command of the search does
  // The search of everything: blocks, functions, notes, commands and projects in one field.
  void open_palette();
  void collect_palette(const Model* m);
  void run_palette_item(const Model* m, const PaletteItem& it);
  void draw_palette(const Model* m);
  [[nodiscard]] bool palette_open() const { return palette_open_; }
  bool palette_open_ = false;
  std::string palette_text_;
  std::vector<PaletteItem> palette_items_;
  int palette_at_ = 0;
  void draw_activity_bar(const Model* m);
  void side_view(SideView v);  // shows it in the side bar; what is there already hides it
  void draw_status_bar(const Model* m);
  void draw_side_bar(const Model* m);
  void side_explorer(const Model& m);
  void side_search(const Model& m);
  void side_changes(const Model& m);
  void draw_settings_window(const Model* m);
  void draw_windows_menu();
  // Tiles over the schema (ADR 0021, 0032): the schema keeps the whole work area behind a
  // dockspace whose central part is empty and lets the mouse through; the side bar, the
  // inspector, the bottom tabs and the chat are tiles — docked in the dockspace (dragged by
  // their tab to any edge, tabbed together), floating inside the main window, or windows of
  // the desktop. Showing, hiding or resizing a tile never changes the schema's size.
  struct Area {
    ImVec2 min{0, 0}, max{0, 0};
    [[nodiscard]] float w() const { return max.x - min.x; }
    [[nodiscard]] float h() const { return max.y - min.y; }
  };
 public:
  enum class Tile { Side, Inspector, Tickets, Agents, Build, Costs, Drift, Run, Terminal, Chat, Count };
  enum class TileMode { Docked, Floating, Window };
  // Where a tile is now (a hidden tile: where it was last).
  [[nodiscard]] TileMode tile_mode(Tile t) const;
  // Moves a tile: into the layout (its last place, or its default edge), floating inside the
  // main window, or out into a window of the desktop. Applied when the tile is drawn next.
  void set_tile_mode(Tile t, TileMode mode);
  void reset_layout() { reset_layout_ = true; }
 private:
  void dock_space();  // the dockspace host over the work area; free_area_ = its central part
  void build_default_layout();
  void apply_dock_requests();
  // Begins the window of a tile (End() always follows); false when it is collapsed or hidden.
  bool begin_tile(Tile t, const std::string& title, bool* open, ImU32 bg, ImVec2 padding, ImGuiWindowFlags extra = 0);
  void tile_menu_items(Tile t);  // dock / float / own window (context menu of the tab and the header button)
  // Alone in its part of the layout a panel has no tab: its first row is the title, the handle to drag it by and
  // the cross (true when pressed). Beside others or floating the tab or the title bar does that.
  [[nodiscard]] bool tile_alone() const;
  bool tile_header(Tile t, const char* title);
  // The first row of a tile that is a window of the desktop (ADR 0080): its name, a right click lists the places, and
  // the button that brings it back into the main window. A tiling compositor draws no title bar of its own.
  void tile_out_header(Tile t, const std::string& title);
  bool begin_editor_window();
  void order_windows();  // the schema at the back, the dockspace over it, floating windows on top
  void fit_view();       // fit the blocks into the part of the schema that no panel covers
  [[nodiscard]] bool bottom_visible() const;
  [[nodiscard]] bool tab_visible(const char* key) const;
  void set_tab_visible(const char* key, bool on);
  void dock_new(Tile t);  // a tile the saved layout does not know yet takes its default edge
  Area work_, free_area_;
  std::uint32_t dock_id_ = 0;
  bool reset_layout_ = false;
  std::array<std::uint32_t, static_cast<std::size_t>(Tile::Count)> last_dock_{};  // node a tile was docked in
  std::array<int, static_cast<std::size_t>(Tile::Count)> loose_{};                // frames it lies over the others unasked
  std::array<int, static_cast<std::size_t>(Tile::Count)> tile_request_{};         // 0 none, 1 dock, 2 float, 3 window
  float chrome_h_ = 0.0f;  // the editor's tab bar and toolbar over the schema (last frame)
  ImVec2 canvas_min_{0, 0}, canvas_max_{0, 0};
  std::string editor_tab_ = "#schema";  // "#schema" or the open file shown
  // Unified AI settings (Project -> AI: Connections, Levels & blocks, MCP & launch; ADR 0011, 0024, 0055).
  void settings_ai(const Model* m);
  void settings_ai_connections();
  void settings_karkas_ai();  // login, account and "schema by Karkas AI" (docs/adr/0062)
  void start_hub_login(const std::string& hub);
  void settings_ai_levels(const Model* m);
  void settings_ai_mcp();
  void open_ai_settings();
  // The window with the program's pages or the project's, at the page last shown there; `page` instead of that one.
  void open_settings_window(bool project, std::optional<SettingsPage> page = std::nullopt);
  void toggle_settings_window();  // the key and the gear: the program's pages, shown or hidden
  // The project's own pages (ADR 0082): what it is, and how it is built, run and tested.
  void project_about_page(const Model* m);
  void project_build_page();
  void save_project_command(const std::string& section, const std::string& key, const std::string& value);
  // The AI the agents use, in a few words, or what it lacks (status bar, chat, start of the settings).
  struct AiStatus {
    std::string text;
    bool ready = false;
    std::string detail;
  };
  [[nodiscard]] AiStatus ai_status() const;
  void start_ai_scan();
  void poll_ai_scan();
  void poll_form_models();  // each frame: the models a server was asked for
  void connect_discovered_api(const models::DiscoveredApi& api);
  void add_discovered_api(const models::DiscoveredApi& api);
  void connect_discovered_mcp(const std::string& client_id, bool switch_mode);
  void disconnect_discovered_mcp(const std::string& client_id);
  void disconnect_discovered_api(const models::DiscoveredApi& api);
  void set_mcp_client(const std::string& client);
  void set_mcp_launch(bool on);
  void fetch_form_models();
  void reload_models();
  void draw_model_chip(const Model& m);
  void start_api_edit(const std::string& tier);  // "+" = a new AI (API or MCP)
  void draw_api_form();
  static void sync_claude_agents(const std::filesystem::path& root, const project::Config& cfg);
  // What the AI pages say over their rows: what was done (and what is left to do by hand), or what failed.
  void ai_say(std::string text, std::string next = {});
  void ai_result(const VoidResult& r);
  bool tier_combo(const char* id, const std::string& current, const char* none_label, std::string* out);
  void set_pin(const std::string& section, const std::string& key, const std::string& tier);  // "" = unpin
  [[nodiscard]] std::string tier_label(const std::string& tier) const;
  [[nodiscard]] std::string effective_model(const Model& m, const std::string& block) const;
  void draw_editor(const Model& m);
  void draw_schema_toolbar(const Model& m);
  void draw_file_header(const Model& m, const std::string& file);  // path and "open in the editor"
  void draw_file_body(const Model& m, const std::string& file);    // the code
  void open_file_tab(const std::string& file, int line = 0);  // a tab of Karkas, at the line when there is one (ADR 0073)
  void draw_inspector(const Model& m);
  // Editing in place (ADR 0033): the card as KSL text, the guarantees one by one, a ticket.
  // Cards go through the KSL diff preview (checked, undoable); tickets are checked and written.
  void inspector_card(const Model& m, const analysis::BlockRow& b);
  void inspector_guarantees(const Model& m, const analysis::BlockRow& b);
  // Pins (docs/adr/0059): the inspector's list and editor of a block's pins ("" = the project's), and the
  // counts behind the pin marks on the schema (per model and per change of a pin).
  void inspector_pins(const std::string& block, const std::string& dir, bool group);
  void refresh_pin_counts(const Model& m);
  [[nodiscard]] int pin_count(const std::string& block) const;
  // Remarks and requests (docs/adr/0064): the inspector's section of a block and the counts behind the
  // marks on the schema (open remarks + pending requests to the block).
  void inspector_remarks(const std::string& block);
  void refresh_remark_counts(const Model& m);
  [[nodiscard]] int remark_count(const std::string& block) const;
  // Team mode (docs/adr/0065): the member a block is assigned to ("" = the organizer's), from team.ksl.
  [[nodiscard]] std::string owner_of(const std::string& block) const;
  // Team mode in the inspector: the team of the project (members, start a team) and a block's assignment
  // with what the member gets (their workspace, the frozen boundary).
  void inspector_team_project();
  void inspector_team_block(const std::string& block);
  void ticket_editor(const Model& m, const std::string& id);
  std::string card_edit_block_, card_edit_buf_, card_edit_base_;
  bool card_saved_ = false;  // sent to the preview; the editor closes when the card on disk changes
  std::string inv_edit_block_;
  std::map<std::string, int> pin_counts_;
  std::uint64_t pin_counts_serial_ = ~0ULL;
  void pins_changed() { ++pins_version_; }
  void remarks_changed() { ++remarks_version_; }
  [[nodiscard]] int pins_version() const { return pins_version_; }
  [[nodiscard]] int remarks_version() const { return remarks_version_; }
  [[nodiscard]] bool has_owners() const { return !owners_.empty(); }  // the project has a team
  int pins_version_ = 0;  // bumped by every change of a pin made here
  int pin_counts_version_ = -1;
  std::string pins_key_;  // block|version of pins_shown_
  std::vector<project::PinEntry> pins_shown_;
  std::string pin_new_, pin_new_until_, pin_edit_text_, pins_msg_;
  bool pin_new_nested_ = false;
  int pin_edit_ = 0;  // P<n> being edited, 0 = none
  std::string pin_edit_block_;
  // The "Pin an instruction..." dialog of a block's context menu.
  std::string pin_dialog_text_, pin_dialog_until_, pin_dialog_msg_;
  bool pin_dialog_nested_ = false;
  bool pin_dialog_group_ = false;
  std::map<std::string, int> remark_counts_;
  std::uint64_t graph_serial_ = ~0ULL;
  int ready_count_ = 0;
  std::map<std::string, std::string> waits_for_;  // ticket → "T-0001, T-0002"
  std::vector<std::pair<std::string, std::string>> owners_;
  std::string team_member_new_, team_msg_;
  int team_pick_ = 0;  // assigned block → member (team.ksl), with the remark counts
  std::uint64_t remark_counts_serial_ = ~0ULL;
  int remarks_version_ = 0;  // bumped by every change made here
  int remark_counts_version_ = -1;
  std::string remarks_key_;  // block|version of the lists shown
  std::vector<project::Remark> remarks_shown_;
  std::vector<project::BlockRequest> requests_shown_;
  std::string remark_new_, remark_reply_, remark_reply_id_, request_to_, request_text_, request_sketch_, request_reason_, remarks_msg_;
  int request_kind_ = 0;  // behaviour | contract | question
  std::vector<std::string> inv_edit_, inv_edit_base_;
  bool inv_saved_ = false;
  std::string ticket_edit_id_, ticket_edit_buf_;
  std::uint64_t ticket_edit_seen_ = 0;
  bool ticket_edit_wait_ = false;
  // bottom panel and stopping agents (ui_panels.cpp, ADR 0019)
  void draw_bottom(const Model& m);
  void bottom_tickets(const Model& m);
  // The graph of tickets (docs/adr/0063): how many are ready, and what each waiting one waits for.
  void refresh_ticket_graph(const Model& m);
  // A command of the CLI through the chat (its output shows there), e.g. "/ticket run-ready".
  void chat_command_now(const std::string& command);
  void bottom_agents(const Model& m);
  void bottom_tests(const Model& m);
  void bottom_costs(const Model& m);
  void bottom_drift(const Model& m);
  // build and run (ui_run.cpp, ADR 0037): the green triangle and the stop square at the right of the
  // menu bar, the Run menu, the Run tab with the output and the program's input.
  void bottom_run(const Model& m);
  // the terminal of the project (ui_terminal.cpp, ADR 0077): its shell starts when its tab is first shown
  struct Console;
  struct ConsoleGone {
    void operator()(Console* c) const;
  };
  std::unique_ptr<Console, ConsoleGone> console_;
  bool terminal_focus_ = false;  // the terminal takes the keyboard in the next frame
  void bottom_terminal(const Model& m);
  void canvas_frame(const Model& m);  // each frame, before anything is drawn
  void editor_frame(const Model* m);  // the same
  void pump_terminal();  // every frame: what the shell wrote goes onto its screen
  void open_terminal();  // its tab in front, with the keyboard
  float draw_run_buttons(const Model* m, float right, float y);  // ends at `right`; returns where it starts
  void run_menu(const Model* m);
  void follow_run();  // starts again what was asked to, notices the end
  void stop_run();
  void run_status_item(const Model* m);  // in the status bar while a run goes on
  void run_program_line(const Model& m);  // the program and its editor
  void start_run(bool build);             // a run going on is stopped and started again
  void show_run_tab();
  void save_run_command(const std::string& command);
  [[nodiscard]] std::string run_status_text() const;
  // notes projects (ui_notes.cpp, ADR 0038): "Programming | Notes" in the Karkas menu, two workspaces;
  // in a notes project topics and notes, their texts edited here, [[links]] drawn as lines.
  bool notes_ = false;
  // Links a longer path of links in the same view already shows are not drawn (ADR 0058); nothing changes in the schema.
  bool hide_transitive_ = false;
  void draw_mode_items();
  void switch_mode(bool notes);
  void notes_tools(const Model& m);
  void inspector_note(const Model& m, const analysis::BlockRow& b);
  void draw_note_dialogs(const Model& m);
  void side_proposals(const Model& m);                               // the notes assistant's proposals (ADR 0039)
  void proposal_buttons(const Model* m, const std::string& id);     // show, approve, reject (chat, side bar)
  void open_note(const Model& m, const std::string& id);  // its text in an editor tab
  void autosave_notes(bool all);  // edited note tabs: saved after a pause (all: now)
  [[nodiscard]] const NoteText* note_of(const Model& m, const std::string& id) const;
  [[nodiscard]] std::string note_id_of_file(const Model& m, const std::string& file) const;
  [[nodiscard]] std::string block_title(const Model& m, const std::string& id) const;  // a note's title, else the id's last part
  [[nodiscard]] std::string new_note_id(const Model& m, const std::string& parent, const std::string& title) const;
  [[nodiscard]] bool note_dirty(const std::string& file) const;
  std::map<std::string, double> note_edited_at_;  // note file → time of its last edit not saved yet
  std::map<std::string, std::string> note_saved_text_;  // note file → text saved, until the model shows it
  std::string note_open_next_;  // a note just made: opened in the editor when the model has it
  std::string note_focus_file_;  // a note just opened: its editor gets the keyboard
  double note_focus_until_ = 0;
  std::string note_dialog_;    // "add_note" | "add_topic" | "retitle" | "remove"
  std::string note_target_;    // the topic a new note goes into, or the note retitled / removed
  std::string note_title_buf_;
  bool note_dialog_focus_ = false;
  // Markdown notes (ADR 0040): a note's tab shows its text, the text rendered, or both side by side; its
  // links lead to notes (a tab), web addresses and files (their programs).
  enum class NoteView { Edit = 0, Split = 1, Preview = 2 };
  std::map<std::string, NoteView> note_view_;  // note file → how its tab shows it
  struct NotePreview {
    std::vector<base::md::Block> doc;
    bool stale = true;  // the editor's text changed since it was parsed
  };
  std::map<std::string, NotePreview> note_preview_;  // note file → its editor's text, parsed
  std::string note_jump_file_;  // a double click on a rendered note: its editor goes to that line
  int note_jump_line_ = 0;
  std::string code_jump_file_;  // a file opened at a line: its tab goes there once the text is loaded
  int code_jump_line_ = 0;
  NoteView note_view_of(const std::string& file);
  void set_note_view(const std::string& file, NoteView v);
  void note_view_buttons(const std::string& file);
  void note_preview(const Model& m, const std::string& file, TextEditor& ed, ImVec2 size);
  // The note a link of note file `from_file` names ("" for none): a [[name]], or a Markdown link's file.
  [[nodiscard]] std::string note_link_target(const Model& m, const std::string& from_file, const std::string& href, bool wiki) const;
  [[nodiscard]] MdLinkKind note_link_kind(const Model& m, const std::string& from_file) const;
  // A link clicked: a note is selected (and opened in a tab when `in_tab`), the rest goes to its program.
  void follow_note_link(const Model& m, const std::string& from_file, const MdClick& c, bool in_tab);
  // Images of Markdown notes (ADR 0041): decoded in the background, drawn in the views; files dropped on
  // the window and images pasted (Ctrl+V) become links at the editor's cursor.
  ImageCache images_;
  [[nodiscard]] MdImageFn note_image_fn(const std::string& note_file);
  void note_files_frame(const Model& m);  // each frame: dropped files, links the worker made
  std::uint64_t note_insert_seen_ = 0;
  std::map<std::string, std::vector<std::string>> note_pending_insert_;  // note file → links to insert
  std::string note_window_focused_;  // the note whose tab had the keyboard this frame
  std::string note_focus_prev_;      // ... and the frame before (Ctrl+V asks it)
  mutable std::map<std::string, std::string> link_cache_;  // "<from>\n<href>\n<wiki>" → the note it names
  mutable const void* link_cache_key_[2] = {nullptr, nullptr};  // the snapshot and note texts it was made of
  std::unique_ptr<RunSession> run_;
  bool run_restart_ = false;      // stopped to start again
  bool run_restart_build_ = true;
  bool run_was_busy_ = false;     // the run ended since the last frame: the build folder changed
  bool run_info_asked_ = false;
  bool run_edit_ = false;         // the program's editor is open
  bool run_edit_focus_ = false;
  std::string run_edit_buf_;
  std::string run_msg_;           // the last problem saving the program
  std::string run_input_;
  bool run_follow_ = true;        // keep the newest output in view
  float run_last_scroll_ = 0.0f;  // of the output, last frame
  std::uint64_t run_serial_ = ~0ULL;
  std::vector<RunLine> run_cache_;
  // "Clear" (with a confirmation) and "Restore (N)" at the right of a panel's first line.
  void panel_actions(const char* key, int shown, int hidden, const std::function<void()>& clear_all,
                     const std::function<void()>& restore);
  void cleared_changed();
  void ask_about(ChatScope scope);  // the chat in front, about this block or ticket
  void interrupt_process(int pid);  // SIGINT, like Ctrl+C in the terminal of the command
  // the orchestrator chat (ui_chat.cpp, ADR 0019) and the live feed of agent runs (ADR 0021)
  void draw_chat_window(const Model* m);
  // The chat itself (ADR 0071): in its tile, or in the middle of the window while the project has no blocks.
  void draw_chat(const Model* m, bool inside_editor);
  [[nodiscard]] bool chat_in_editor(const Model* m) const;
  void sync_chat();  // chat_cache_ and what is read from it, when the conversation changed
  void chat_dialog(const Model* m, bool inside_editor);
  void chat_user(const Model* m, const ChatEntry& e, float x, float col);
  void chat_steps(const ChatTurn& t, float col, bool running);
  void chat_answer(const Model* m, std::size_t i, float col, bool last);
  void chat_output(const std::string& text, const std::vector<ui::TextSpan>& spans, float col, bool whole);
  void chat_change(const Model* m, const std::string& id, float col);  // what it is for; approve, reject, show, edit
  void chat_box(const Model* m, ImVec2 at, float w, float h, bool inside_editor);
  void chat_options_menu(bool inside_editor);
  void chat_scope_menu(const Model* m);
  [[nodiscard]] std::string chat_scope_name(const Model* m) const;
  void chat_start(const Model* m, ImVec2 area, ImVec2 avail, float x, float col, float box_y, float box_h, float alpha);
  float chat_waiting(float x, float y, float col, bool draw);  // the height of the notice about MCP turns (0 = none)
  void chat_live(const Model* m);
  void live_step(const FeedRun& run, const FeedStep& s, std::size_t i);
  void set_auto(bool on);  // [agents] auto_approve in karkas.toml
  // [agents] mode (ADR 0024): "api" or "mcp"; mode mcp writes the Claude Code subagents if missing.
  void set_mode(const std::string& mode);
  void fit_mcp_models();  // [mcp.*] maps fitted to the API ones (Claude tiers of the same strength)
  // Turns of agents waiting for their MCP client (read at most once a second).
  const std::vector<models::McpTurn>& mcp_waiting();
  std::vector<models::McpTurn> mcp_waiting_;
  double mcp_polled_ = -10.0;
 public:
  // Opens the chat window on the live feed of one run (journal file name; "" = follow the active run).
  void open_live(const std::string& journal);
 private:
  void show_picker(bool create = false);
  void show_picker_for(bool create, bool notes);  // the picker of one workspace (ADR 0038)
  void go_to(const Model& m, const std::string& id);  // open the level of a block and select it
  ImVec4 color_of(const Model& m, const std::string& id) { return colors_.get(*m.snap, m.serial, id); }
  // prototype mode (ui_prototype.cpp, ADR 0035): ghost blocks and dependencies the human
  // sketches on a level, given to the architect (or the orchestrator) when approved.
  bool proto_on_ = false;
  agents::Sketch sketch_;
  std::string sketch_msg_;                  // the last problem or what was done
  std::filesystem::file_time_type sketch_mtime_{};  // of prototype.json as we last read or wrote it
  double sketch_polled_ = 0;                // the engine writes it too (after a design): re-read when it changes
  std::map<std::uintptr_t, std::string> sketch_nodes_;  // node id → sketch block id (this frame)
  std::map<std::string, std::pair<ImVec2, ImVec2>> sketch_socks_;  // sketch block id → in / out socket (canvas)
  std::set<std::string> sketch_placed_;     // sketch nodes positioned in the node editor
  std::set<std::string> sketch_positioned_;  // realized blocks given the sketch's place once
  std::map<std::string, ImVec2> sketch_apply_;  // ... to be moved there in the node editor now
  std::string sketch_target_;               // sketch block of the open menu / dialog ("" = a new one)
  bool sketch_dialog_ = false;
  bool sketch_add_center_ = false;          // "+ block" pressed: the dialog opens at the view's center
  ImVec2 sketch_new_pos_{0, 0};
  ImVec2 bg_menu_at_{0, 0};                 // where the canvas menu was opened (canvas coordinates)
  std::string sk_name_, sk_purpose_;
  int sk_kind_ = 0;
  // The functions and ports of the block in the dialog: a direction (0 fn, 1 in, 2 out), the rest of the line, and the
  // port the row showed when the dialog opened ("fn update"; dependencies that reach it follow a rename).
  struct SketchRow {
    int dir = 0;
    std::string text;
    std::string was;
  };
  std::vector<SketchRow> sk_ports_;
  int sk_port_focus_ = -1;   // the row that takes the keyboard (a new one)
  bool sk_add_port_ = false;  // the dialog opens with a new function row
  History<agents::Sketch> sketch_undo_;  // the sketch before its last changes (Undo in design mode)
  // Design mode: everything the schema's tools make goes to the sketch; the schema itself is not edited.
  [[nodiscard]] bool designing() const { return proto_on_ && !notes_; }
  [[nodiscard]] bool design_here() const { return designing() && sketch_.scope == req_.scope; }
  void sketch_remember();  // before a change of the sketch
  void add_block_here();   // "+", Add block: a block of the schema, in design mode one of the sketch
  void undo_sketch();
  [[nodiscard]] bool can_undo_sketch() const { return !sketch_undo_.empty(); }
  void reload_sketch();  // when the file on disk is another one: the engine writes it too
  void sketch_menu_of(const std::string& id) { sketch_target_ = id; }  // the block the menu is opened for
  std::map<std::string, ImVec2> take_realized() { return std::exchange(sketch_apply_, {}); }  // the places place_realized found
  void hide_sketch();  // nothing of it is drawn in this frame
  void edit_sketch_block(const std::string& id);  // its dialog
  void new_sketch_block(ImVec2 at);               // the dialog of a new one
  void load_prototype();
  void save_prototype();
  void set_prototype(bool on);
  void draw_prototype_bar(const Model& m);
  void draw_sketch(const Model& m, int underlay_channel);  // inside the node editor (ui.cpp)
  void sketch_new_link(std::uintptr_t a, std::uintptr_t b, const std::map<std::uintptr_t, std::string>& pin_of);
  void sketch_popups(const Model& m);  // the menu of a sketch block and the block dialog
  void send_prototype(const Model& m);
  void place_realized(const Model& m);  // realized blocks take the places the human drew them at
  std::map<std::uintptr_t, std::string> sketch_pin_of_;  // pin id → sketch block id (this frame)
  std::map<std::uintptr_t, std::string> sketch_pin_port_;  // pin id → "fn update" of a function or port row of a sketch block
  std::map<std::string, ImVec2> sketch_port_socks_;        // "<block id>|fn update" → its socket (canvas)
  // schema (ui.cpp)
  void draw_address(const Model& m, float width);
  [[nodiscard]] float address_width(const Model& m) const;
  void navigate_path(const Model& m, const std::string& text);
  void draw_graph(const Model& m);
  void draw_empty(const Model& m);  // an empty level: its first block; an empty project: the chat
  void draw_dialogs(const Model& m);
  void enter(const std::string& scope);
  void select(const std::string& id);
  void settings_changed();
  // Default size of a block at scale 1 (the text fits at font scale 1) and its size now.
  std::pair<float, float> base_size(const Model& m, const std::string& id) const;
  std::pair<float, float> node_size(const Model& m, const std::string& id) const;
  // Ports of a block from a per-model map (the snapshot keeps them in one flat list).
  const std::vector<const analysis::PortRow*>& ports_of(const Model& m, const std::string& id) const;
  mutable std::uint64_t ports_serial_ = ~0ULL;
  mutable std::unordered_map<std::string, std::vector<const analysis::PortRow*>> ports_cache_;
  mutable std::uint64_t node_serial_ = ~0ULL;
  mutable std::unordered_map<std::string, std::size_t> node_index_;
  void save_view(const Model& m, bool reset_sizes = false, const std::string& reset_one = "");
  void set_all_levels(const Model& m, bool on);
  void propose_unlink(std::vector<LinkDesc> links);  // KSL preview, then removal

  Worker& w_;
  GuiSettings& settings_;
  bool persist_ = true;
  Request req_;
  ax::NodeEditor::EditorContext* ed_ = nullptr;
  BlockColors colors_;
  std::string applied_layout_;
  std::string navigated_view_;
  std::map<std::string, std::pair<float, float>> placed_;  // node positions we set
  std::set<std::string> active_blocks_;
  double pulse_ = 0;
  double loading_since_ = -1;  // no model of the project yet: the cube of the logo turns
  void draw_loading(const Area& area);
  bool quit_ = false;
  std::function<void()> wake_;
  std::filesystem::path root_;  // the open project
  std::unique_ptr<ProjectPicker> picker_;
  bool picker_open_ = false;
  std::optional<std::filesystem::path> open_request_;
  // shell
  SideView side_ = SideView::Explorer;
  bool show_settings_ = false;  // the settings window
  SettingsPage settings_page_ = SettingsPage::Look;
  SettingsPage program_page_ = SettingsPage::Look, project_page_ = SettingsPage::ProjectAbout;  // last shown of each
  ProjectInfo project_info_;  // read when the project window opens and after a change of karkas.toml
  bool project_info_stale_ = true;
  std::map<std::string, std::string> project_edit_;  // the command fields while they are typed in, by key
  std::string project_msg_;  // the last save: its error, or what was written
  bool project_msg_failed_ = false;
  project::Config cfg_;  // karkas.toml of the project (models, levels, blocks, roles)
  // "This ticket was worked on by another AI (was); the agents now go to ..." (ADR 0081).
  [[nodiscard]] std::string other_ai_text(const std::string& was) const;
  std::string cfg_error_;
  std::string api_edit_;  // API being edited ("" none, "+" new)
  char api_name_[32] = {};
  char api_model_[96] = {};
  char api_url_[160] = {};
  char api_env_[64] = {};
  char api_mcp_client_[32] = {};
  int api_provider_ = 1;  // 0 = anthropic, 1 = openai_compat, 2 = mcp
  int api_preset_idx_ = 0;  // 0 = Custom, 1..N = models::provider_presets()
  std::vector<std::string> api_live_models_;
  std::string api_fetch_msg_;
  bool api_fetching_ = false;
  [[nodiscard]] bool fetching_models() const { return api_fetching_; }
  [[nodiscard]] bool editing_api() const { return !api_edit_.empty(); }
  bool reset_sizes_ = false;  // the sizes of the blocks in this view go back to what their text needs
  struct ModelFetchState {
    std::mutex mu;
    bool done = false;
    std::vector<std::string> models;
    std::string error;
  };
  std::shared_ptr<ModelFetchState> api_fetch_;
  // Karkas Hub login by device code, run on a thread (docs/adr/0062).
  struct HubLoginState {
    std::mutex mu;
    bool waiting = false;
    std::string user_code, verify_url, message;
  };
  std::shared_ptr<HubLoginState> hub_login_ = std::make_shared<HubLoginState>();
  // Async AI discovery + health check (ADR 0055).
  struct AiDiscoveryState {
    std::mutex mu;
    bool scanning = false;
    bool has_result = false;
    models::DiscoveryResult result;
    models::AiHealth health;
    std::uint64_t serial = 0;
  };
  std::shared_ptr<std::atomic<bool>> alive_;
  std::shared_ptr<AiDiscoveryState> ai_disc_;
  std::uint64_t ai_disc_seen_ = 0;
  models::DiscoveryResult ai_res_;
  models::AiHealth ai_health_;
  bool ai_scanning_ = false;
  bool ai_scanned_once_ = false;
  bool ai_show_all_ = false;
  int ai_extra_levels_ = 0;
  std::string ai_msg_;
  bool ai_failed_ = false;
  std::string ai_next_step_;
  std::string launch_now_;                 // who starts by itself here ("" = none): models::resolve_launch, ADR 0075, 0076
  std::vector<std::string> launch_clients_;  // the headless MCP clients ready for this project: models::launch_clients
  std::string filter_;       // of the tree
  std::string tree_scope_;   // the level the tree was opened to
  char search_[128] = {};
  bool focus_search_ = false;
  std::vector<std::string> open_files_;                         // code tabs of the editor
  std::map<std::string, std::unique_ptr<TextEditor>> editors_;  // per open file
  std::map<std::string, std::string> editor_loaded_;            // text shown per file
  std::map<std::string, unsigned> editor_colors_;               // theme::version() each one was colored with
  unsigned schema_colors_ = 0;                                  // the same of the schema
  void schema_colors();
  std::string select_tab_;     // tab to bring forward next frame ("#schema" or a file)
  std::string bottom_select_;  // bottom panel tab to bring forward next frame
  Cleared cleared_;            // rows removed from the bottom panels (display only)
  std::map<int, double> interrupted_;  // pid → time SIGINT was sent (Kill appears after a while)
  // orchestrator chat
  std::unique_ptr<Chat> chat_;
  bool show_chat_ = false;
  bool chat_focus_ = false;
  int chat_mode_ = 0;  // 0 task, 1 bug
  // What a message is about (ADR 0034): follows the last block or ticket selected; "Whole
  // project" until the next selection.
  ChatScope chat_scope_;
  std::string scope_seen_block_, scope_seen_ticket_;
  void update_chat_scope(const Model& m);
  ui::WrapInput chat_field_;
  std::uint64_t chat_serial_ = ~0ULL;
  unsigned chat_colors_ = 0;  // theme::version() the outputs were colored with
  std::vector<ChatEntry> chat_cache_;
  std::vector<ChatTurn> chat_turns_;  // of chat_cache_
  struct ChatShown {                  // what is read from a result, once
    ChatAnswer answer;
    std::vector<std::string> next, changes, proposals;
    bool prose = false;  // an answer in words (the notes assistant), not the output of a command
    std::vector<ui::TextSpan> spans;
  };
  std::vector<ChatShown> chat_shown_;  // per entry of chat_cache_
  bool chat_was_inside_ = false;       // the chat was in the middle of the window
  bool chat_greeted_ = false;          // its box got the keyboard when the empty project was opened
  int chat_scroll_ = 0;            // frames in which the end of the conversation comes into view
  int chat_tab_ = 0;               // 0 dialog, 1 live feed of the agents
  int chat_tab_select_ = -1;       // tab to bring forward next frame
  bool chat_window_focus_ = false;
  std::unique_ptr<JournalFeed> feed_;
  ui::TextSelect chat_sel_;        // mouse selection of the chat's texts
  std::string live_journal_;       // run shown in the live feed
  bool live_follow_ = true;        // follow the newest active run
  std::size_t live_seen_ = 0;      // steps shown last frame (scroll down on new ones)
  std::set<std::string> live_open_;  // expanded steps ("journal#index")
  float live_list_w_ = 0.0f;
  // schema changes (side bar) and their ghost on the schema (ADR 0021)
  bool ghost_on_ = true;          // draw the selected change on the schema
  std::string ghost_shown_;       // change whose level was opened (navigate once per selection)
  bool change_editing_ = false;
  std::string change_edit_id_;
  std::string change_edit_buf_;
  std::string edit_change_next_;  // "Edit" pressed in the chat: open this change in edit mode
  // address bar
  bool editing_path_ = false;
  bool focus_path_ = false;
  char path_buf_[256] = {};
  std::string path_error_;
  // highlighting (hover, Shift+click)
  std::set<std::string> pinned_;  // blocks whose links stay lit
  // Blocks selected with Ctrl+Shift+click, in order (docs/adr/0072): of any level, lit with the links between them
  // until Esc; a message of the chat stays inside them.
  std::vector<std::string> picked_;
  [[nodiscard]] bool is_picked(const std::string& id) const { return std::find(picked_.begin(), picked_.end(), id) != picked_.end(); }
  void pick(const std::string& id);
  void clear_picks();
  std::vector<std::string> scope_seen_picks_;
  int slash_at_ = 0;  // the line chosen in what "/" offers
  bool slash_open_ = false;  // the mouse is on it
  std::string blocks_title(const Model* m, const std::string& ids, bool full) const;  // "ring, dsp" for a message's scope
  bool chat_slash_menu(ImVec2 box, float w, bool enter);
  std::vector<LinkDesc> menu_links_;  // links of the line whose menu is open
  std::string menu_line_key_;          // its key (for "Straighten the line")
  int suppress_bg_menu_ = 0;           // frames in which the editor's background menu is ignored
  // Lines bent by the user (ADR 0022): the points a line passes through, as (u, v) in the frame of
  // its ends, by the line's key; kept in .karkas/bends.json.
  std::map<std::string, std::vector<ImVec2>> bends_;
  std::uint64_t bends_version_ = 0;  // bumped on every change: the plan of lines is made again
  std::set<std::string> ortho_;      // lines routed by "Arrange": drawn with right angles (ADR 0042)
  std::map<std::string, std::vector<ImVec2>> nested_routes_;  // the nested view's lines around its blocks (ADR 0044)
  std::size_t nested_routes_sig_ = 0;                          // of the picture they were made for
  std::string bend_drag_key_;    // the line whose bend is dragged
  int bend_drag_index_ = -1;     // that bend
  std::string bend_drag_label_;  // the handle pressed (the same id keeps it pressed)
  void load_bends();
  void save_bends();
  std::string canvas_selected_;   // the selection the canvas shows (its own, or set from req_.selected)
  std::string hover_unit_;        // block under the mouse on the schema (last frame)
  std::string tree_hover_;        // block under the mouse in the tree (this frame)
  std::string hover_frame_;       // opened group whose path bar is under the mouse
  bool fit_on_apply_ = false;     // fit the view when the next layout arrives (open/close)
  [[nodiscard]] bool canvas_hovered() const { return canvas_hovered_; }
  bool canvas_hovered_ = false;   // the mouse is over the schema canvas (it sets its own cursor)
  bool drag_from_node_ = false;   // the left drag started on a block (move cursor)
  bool locked_press_ = false;     // locked: the left press was on a block or a point (a hint while dragging)
  // block resizing
  std::string resizing_;
  std::pair<float, float> resize_start_{0, 0};
  std::pair<float, float> resize_mouse_{0, 0};
  std::pair<float, float> live_size_{0, 0};
  std::map<std::string, std::pair<float, float>> sizes_;  // saved, not in the model yet; {0,0} = auto
  std::uint64_t sizes_serial_ = 0;
  std::uintptr_t hover_pin_ = 0;  // connection point under the mouse (last frame)
  bool relayout_ = false;  // "auto layout": re-apply positions from the next model
  std::uint64_t relayout_serial_ = 0;
  // "Arrange" (ADR 0042): blocks laid out in ranks, every line routed between the blocks (its bends);
  // one step back to how the level was.
  bool arrange_request_ = false;
  struct ArrangeUndo {
    std::string view;
    std::map<std::string, layout::Pos> manual;           // the level's positions before
    std::map<std::string, std::vector<ImVec2>> bends;    // its lines' bends before (empty: straight)
    std::set<std::string> ortho;                         // which of them were drawn with right angles
  };
  std::optional<ArrangeUndo> arrange_undo_;
  void arrange_buttons(const Model& m);  // the toolbar's "Arrange" and its way back
  // ADR 0043: the schema's tool bar fits its panel (rows wrap); lines with right angles; the
  // schema alone over the window (the panels come back as they were).
  float toolbar_w_ = 0;  // last frame
  void schema_tools(const Model& m);
  void view_button();  // the menu of what the schema shows
  struct SchemaOnly {
    bool side, inspector, bottom, activity, status, chat;
  };
  std::optional<SchemaOnly> schema_only_;
  void set_schema_only(bool on);
  void square_lines(bool on);
  // Mouse on the schema (ADR 0045): locked — move around, open levels, select, look at contents;
  // free — everything (move, resize, link, bend, edit through menus and tool bars).
  void set_schema_locked(bool on);
  void lock_button();
  // dialogs
  std::string dialog_;  // "add_block", "add_port", "rename", "merge", "split"
  std::string back_to_;  // the form a preview of a change came from: "Back" opens it again, filled
  std::string target_;
  char buf_name_[64] = {};
  char buf_purpose_[160] = {};
  char buf_spec_[160] = {};
  char buf_thread_[32] = "main";
  int kind_ = 1;  // leaf
  int dir_ = 0;   // in
  bool preview_open_ = false;
  int navigate_ = 0;  // frames until "fit to content" (node sizes are known after drawing)
};

}  // namespace kk::gui
