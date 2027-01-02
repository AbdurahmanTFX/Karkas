#pragma once
// What the parts of the window share (docs/adr/0094): the open project and its sessions, what is shown and selected, and
// what one part asks of another for the next frame. A part keeps everything else to itself; it changes another part
// through that part's functions or through `ask`, never by its fields.
#include <imgui.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "kk/gui/block_colors.hpp"
#include "kk/gui/chat.hpp"
#include "kk/gui/cleared.hpp"
#include "kk/gui/feed.hpp"
#include "kk/gui/run.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

// The tabs of the editor that are no files: the schema, and the page of the library of ready blocks (docs/adr/0103, 0108).
inline constexpr const char* kSchemaTab = "#schema";
inline constexpr const char* kLibraryTab = "#library";

// One window, two sets of pages (ADR 0082): the program's (Look .. Account, Guide) and the project's (ProjectAbout .. AiMcp).
enum class SettingsPage { Look, Schema, Keys, Account, AiConnect, AiWho, AiMcp, Guide, ProjectAbout, ProjectBuild };
[[nodiscard]] constexpr bool project_page(SettingsPage p) {
  return p == SettingsPage::ProjectAbout || p == SettingsPage::ProjectBuild || p == SettingsPage::AiConnect || p == SettingsPage::AiWho ||
         p == SettingsPage::AiMcp;
}

// A block of the library on its way to the schema: the kind of what is dragged, its name is the data (docs/adr/0108).
inline constexpr const char* kLibraryDrag = "kk_library_block";

enum class SideView { Explorer, Search, Changes, Library };

struct Area {
  ImVec2 min{0, 0}, max{0, 0};
  [[nodiscard]] float w() const { return max.x - min.x; }
  [[nodiscard]] float h() const { return max.y - min.y; }
};

// What a tab of the window shows of its project (docs/adr/0111): all of it, one of its blocks as if that were the project, or a ready block
// of the library, which is only looked at.
struct Seen {
  std::string block;    // "" = the whole project
  std::string library;  // "" = a project of the human's own
  std::string variant;  // of the code of that one: "python.sqlite"
  bool operator==(const Seen&) const = default;
  [[nodiscard]] bool whole() const { return block.empty() && library.empty(); }
};

class State {
 public:
  // `persist`: save settings changes to ~/.config/karkas/gui.json; `wake` redraws the window from another thread.
  State(Worker& worker, GuiSettings& settings, bool persist, std::filesystem::path root, std::function<void()> wake, Seen seen = {});
  ~State();
  State(const State&) = delete;
  State& operator=(const State&) = delete;

  // --- the open project ---
  Worker& worker;
  GuiSettings& settings;
  const std::filesystem::path root;
  const std::function<void()> wake;
  const Seen seen;
  const bool notes;     // a notes project (ADR 0038): topics and notes, their texts edited here, [[links]] drawn as lines
  bool design = false;  // prototype mode (ADR 0035): what the human sketches is on the schema
  bool tool = false;    // the AI of the user works in its own chat (docs/adr/0123): no agents of Karkas here, their controls are not shown
  double pulse = 0;     // the time of this frame
  Request req;          // what the worker prepares: the level, the selection, the open file
  Cleared cleared;      // rows removed from the bottom panels (display only)
  Chat chat;            // the karkas commands a user would type, as a conversation
  RunSession run;       // `karkas run`: the program built and started
  JournalFeed feed;     // the journals of the agents' runs, as they grow
  // False once the project is closed: a thread started by a part looks at it before it wakes the window.
  const std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);

  // --- what is shown ---
  struct SchemaOnly {  // the panels as they were before the schema took the whole window (ADR 0043)
    bool side, inspector, bottom, activity, status, chat;
  };
  struct Shown {
    SideView side = SideView::Explorer;
    bool chat = false;
    bool settings = false;  // the settings window, at `page`
    SettingsPage page = SettingsPage::Look;
    SettingsPage program_page = SettingsPage::Look, project_page = SettingsPage::ProjectAbout;  // last shown of each
    std::vector<std::string> files;                                                             // the file tabs of the editor
    bool library = false;                                                                       // the tab with the page of the library is open
    std::string tab = kSchemaTab;
    std::string layout;        // the layout whose places the schema's blocks have; "": they are placed anew
    bool direct_only = false;  // links a longer path in the same view already shows are not drawn (ADR 0058)
    std::optional<SchemaOnly> schema_only;
  } shown;
  struct Room {
    Area work, free;     // the work area of the window; its part that no docked panel covers
    float chrome_h = 0;  // the editor's tab bar and toolbar over the schema (last frame)
  } room;

  // --- what a part is asked to do in the next frame; whoever does it clears it ---
  struct Ask {
    std::string editor_tab;  // to the front: kSchemaTab or a file
    std::string bottom_tab;
    int chat_tab = -1;         // 0 dialog, 1 live feed
    bool chat_window = false;  // the chat's window to the front
    bool chat_box = false;     // ... its box takes the keyboard
    std::string chat_text;     // into its box; whoever reads it there sends it
    // A block of the library let go over the schema: the group it comes into ("" = the top), the block that calls it; `here`: it stands at
    // x, y of the level that is shown, else inside a group.
    struct Drop {
      std::string node, into, user;
      std::string variant = {};  // "" = as the filter of the library asks
      bool here = false;
      float x = 0, y = 0;
    };
    std::optional<Drop> library_drop;
    bool search_box = false;
    bool library_box = false;  // the search of the library takes the keyboard
    bool terminal = false;  // the terminal takes the keyboard
    std::string code_file;  // a file opened at a line: its tab goes there once the text is loaded
    int code_line = 0;
    std::string note_file;  // a double click on a rendered note: its editor goes to that line
    int note_line = 0;
    std::string note_keyboard;                     // a note just opened: its editor gets the keyboard
    int fit_frames = 0;                            // frames until "fit to content" (node sizes are known after drawing)
    bool fit_next = false;                         // fit the view when the next layout arrives (open/close)
    bool arrange = false;                          // "Arrange" the level (ADR 0042)
    bool reset_sizes = false;                      // the blocks of this view go back to the size of their text
    bool reset_layout = false;                     // the panels as at first
    bool block_ai = false;                         // the list of AIs for the chosen block, over the schema (docs/adr/0131)
    bool sketch_block = false;                     // "+ block": the dialog of a new sketch block at the view's center
    std::string edit_change;                       // a schema change to open in edit mode
    bool project_info = true;                      // read again what the project window shows
    std::optional<std::filesystem::path> project;  // open this one ("" = the start page)
    struct Another {
      std::filesystem::path root;
      Seen seen;
    };
    std::optional<Another> tab;                    // open a tab of this: a block of this project, or one of the library
    bool take = false;                             // from the tab of a ready block: take it into the project it was opened from
    std::optional<std::string> zip;                // the dialog that makes one: of this block, "" = of the project (docs/adr/0115)
    std::optional<std::string> send;               // the dialog with the blocks in this one that can go to the library, "" = of the project
    enum class Tab { Stay, Next, Previous, Close } project_tab = Tab::Stay;
    bool quit = false;
  } ask;

  // --- lit on the schema and in the tree ---
  struct Lit {
    std::set<std::string> active;  // an agent works on them now
    std::set<std::string> pinned;  // their links stay lit
    // Blocks selected with Ctrl+Shift+click, in order (docs/adr/0072): of any level, lit with the links between them
    // until Esc; a message of the chat stays inside them.
    std::vector<std::string> picked;
    bool ghost = true;        // draw the selected change on the schema (ADR 0021)
    std::string ghost_shown;  // the change whose level was opened (once per selection)
    // The change a dropped block became, until it is approved or rejected: the schema asks for that where the block was let go.
    struct Dropped {
      std::string change;
      bool here = false;
      float x = 0, y = 0;
    } dropped;
    std::string tree_hover;   // the block under the mouse in the tree (this frame)
    std::set<std::string> touched;  // the AI of the user changed them since it was asked last (docs/adr/0123)
    std::set<std::string> missing;  // the last check names them
  } lit;

  // --- the edit dialogs: any part opens one, the shell draws it ---
  struct Dialog {
    std::string open;    // "add_block", "add_port", "rename", "merge", "split"
    std::string target;  // the block it is about
    bool preview = false;
    bool pin_group = false;  // the pinned instruction is for the blocks inside too
  } dialog;
  struct NoteDialog {
    std::string open;    // "add_note" | "add_topic" | "retitle" | "remove"
    std::string target;  // the topic a new note goes into, or the note retitled / removed
    std::string title;
    bool focus = false;
  } note_dialog;

  // --- the chat ---
  // What a message is about (ADR 0034): follows the last block or ticket selected; "Whole project" until the next one.
  ChatScope chat_scope;
  std::string chat_scope_seen;  // the selection it was taken from
  struct Live {                 // the run shown in the live feed
    std::string journal;
    bool follow = true;    // the newest active run
    std::size_t seen = 0;  // steps shown last frame (scroll down on new ones)
  } live;

  // --- what may be done here ---
  [[nodiscard]] bool only_looks() const { return !seen.library.empty(); }                  // nothing is changed, built or run
  [[nodiscard]] bool locked() const { return settings.schema_locked || only_looks(); }     // the blocks stay where they are
  [[nodiscard]] bool within(const std::string& id) const;  // of what the tab shows of the project

  // --- going around ---
  void enter(const std::string& scope);
  [[nodiscard]] bool at_top() const { return req.scope == seen.block; }
  void select(const std::string& id) { req.selected = id; }
  void open_alone(const std::string& block);  // a tab of its own, as if it were a project (docs/adr/0111)
  void go_to(const Model& m, const std::string& id);  // open the level of a block and select it
  [[nodiscard]] bool is_picked(const std::string& id) const;
  void pick(const std::string& id);
  void clear_picks() { lit.picked.clear(); }
  void open_file(const std::string& file, int line = 0);  // a tab of Karkas, at the line when there is one (ADR 0073)
  void side_view(SideView v);                             // shows it in the side bar; what is there already hides it
  void show_side(SideView v);                             // shows it there, whatever was
  void open_library();                                    // the tab with its page in front
  void close_library();
  [[nodiscard]] bool library_shown() const;  // its list or its page: the worker reads it
  // The window with the program's pages or the project's, at the page last shown there; `page` instead of that one.
  void open_settings(bool project, std::optional<SettingsPage> page = std::nullopt);
  void toggle_settings();  // the key and the gear: the program's pages, shown or hidden
  void set_schema_only(bool on);

  // --- the chat, from anywhere ---
  void ask_about(ChatScope scope);  // the chat in front, about this block or ticket
  // A command of the CLI through the chat (its output shows there), e.g. "/ticket run-ready".
  // In mode tool nobody answers here: the request goes into the clipboard, for the chat of the user's AI.
  void hand_over(const std::string& text);
  [[nodiscard]] const char* talk_name() const;  // of the panel where the work is talked about
  void run_command(const std::string& command);
  void open_live(const std::string& journal);  // the live feed of one run (journal file name; "" = follow the active run)
  // Nothing drawn and no file open yet: the side panels would be empty.
  [[nodiscard]] bool bare(const Model* m) const;
  // The project has no blocks yet: the window is a conversation (ADR 0071).
  [[nodiscard]] bool conversation(const Model* m) const;

  void settings_changed();  // applies and saves them
  void cleared_changed();
  // Everything the schema's tools make goes to the sketch; the schema itself is not edited.
  [[nodiscard]] bool designing() const { return design && !notes; }
  ImVec4 color_of(const Model& m, const std::string& id) { return colors_.get(*m.snap, m.serial, id); }

 private:
  bool persist_ = true;
  BlockColors colors_;
};

}  // namespace kk::gui
