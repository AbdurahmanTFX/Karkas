#pragma once
// Background thread of karkas-gui (6.4, 14.8): owns the index, runs layouts, applies edits
// and watches the project with inotify. The GUI thread only reads finished Models.
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "kk/gui/cleared.hpp"
#include "kk/agents/notes_agent.hpp"
#include "kk/analysis/folders.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/base/markdown.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/edit.hpp"
#include "kk/edit/notes.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/guarantees/sheet.hpp"
#include "kk/layout/layout.hpp"
#include "kk/models/metrics.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/online.hpp"
#include "kk/shop/taking.hpp"

namespace kk::guarantees {
class Book;
}  // namespace kk::guarantees

namespace kk::gui {

struct Reading;
class Reader;

namespace fs = std::filesystem;

// A selected schema change drawn on the schema before it is applied (ADR 0021): new blocks,
// ports added or removed, links added or removed, the blocks it edits, and the level (with
// the groups to open in place) that shows all of it.
struct GhostPort {
  std::string block, name, dir;  // dir: in | out | fn
  bool added = true;
};
struct GhostLink {
  std::string kind, src_block, src_port, dst_block, dst_port;
  bool added = true;
};
struct GhostBlock {
  std::string id, kind, purpose;
  std::vector<GhostPort> ports;
};
struct ChangeGhost {
  std::string id;
  std::vector<GhostBlock> blocks;
  std::vector<GhostPort> ports;
  std::vector<GhostLink> links;
  std::vector<std::string> touched;  // existing blocks whose cards change
  std::string scope;                 // level to open ("" = root)
  std::vector<std::string> expand;   // groups of that level to open in place
  std::string error;
  [[nodiscard]] bool empty() const { return blocks.empty() && ports.empty() && links.empty() && touched.empty(); }
};

// What "build and run" starts (ADR 0037), worked out in the worker when the GUI asks.
struct RunInfo {
  bool known = false;
  std::string shown;        // the program (from the project root) or the command
  std::string run_command;  // [project] run_command as written ("" = the program Karkas builds)
  std::string generated;    // the program Karkas's generated CMake builds ("" = none)
  std::string error;        // nothing to run: why
  std::vector<std::string> candidates;  // programs in the build folder, newest first
};

// A note of a notes project (ADR 0038): its file (from the project root) and text; the first lines shown
// on the schema, and a Markdown note's text parsed (ADR 0040), worked out off the UI thread.
struct NoteText {
  std::string file, text;
  bool markdown = false;
  std::vector<std::string> preview;
  std::shared_ptr<const std::vector<base::md::Block>> doc;
};

// A link for a note's editor to insert at its cursor (ADR 0041): images dropped on the window or pasted.
struct NoteInsert {
  std::uint64_t id = 0;  // increasing: the UI inserts each one once
  std::string note_file, text;
};

// A ready block as the project has it: under which name, and which variant of its code.
struct TakenNode {
  std::string block, language, base;
  bool operator==(const TakenNode&) const = default;
};
// The library of ready blocks beside this project (docs/adr/0096, 0103).
struct ShopInfo {
  std::shared_ptr<const shop::Catalogue> nodes;  // null until its page was open
  std::map<std::string, TakenNode> taken;        // by node
  std::vector<std::string> languages;            // of the project, by id
  bool open = false;                             // the project chooses its language later (lang auto)
  bool imported = false;                         // it has code that was there before Karkas
  std::vector<shop::News> news;                  // newer and withdrawn versions of what the project took
  std::vector<std::string> idle;                 // blocks that came with others of the library, nothing needs them any more
};

// Which tickets wait for others (docs/adr/0063).
struct TicketOrder {
  int ready = 0;                                 // nothing holds them up
  std::map<std::string, std::string> waits_for;  // ticket → "T-0001, T-0002"
};

// What the last Worker::pack_block came to: the node there is now, or why there is none.
struct Packing {
  std::string node, error;
  std::uint64_t count = 0;  // how many there were
};

// What the last Worker::take_nodes came to: the change it proposed, or why there is none.
struct Taking {
  std::string change, error;
  std::uint64_t count = 0;  // how many there were
};

struct Request {
  std::string scope;      // "" = root
  std::string selected;   // block
  std::string open_file;  // relative to the project root
  std::string ticket;     // selected ticket
  std::string change;     // selected change
  bool over = true;       // it is drawn over the schema
  bool all_levels = false;
  bool show_use = false;
  bool shop = false;  // its page is open
  bool agent_view = false;  // what agents see of the selected block is looked at
  float char_w = 7.0f;
  float line_h = 17.0f;
  float block_scale = 1.0f;  // default size of blocks (settings)
  std::vector<std::string> expanded;  // groups of this level opened in place (sorted)
  bool operator==(const Request&) const = default;
};

// What the changes a user makes came to. A model shows it together with the project as it is after them.
struct Outcome {
  std::string message;
  std::string pending_title, pending_preview, pending_error;
  bool has_pending = false;
  bool can_undo = false;
  // The last edit of a ticket by hand (ADR 0033): its error, and a counter of the saved ones.
  std::string ticket_edit_error;
  std::uint64_t ticket_edit_saved = 0;
  RunInfo run;
  std::vector<NoteInsert> note_inserts;  // the last links made for notes' editors, oldest first (ADR 0041)
  Taking took;
  Packing packed;
  // The work of the user's AI (docs/adr/0123): whether it is done is being looked at, or why that could not be; the snapshot somebody
  // thinks of going back to, with what would be lost.
  bool checking = false;
  std::string check_error;
  struct Back {
    std::string id;
    edit::Changed lost;
    std::string error;
  } back;
};

// Code nobody has cut into blocks (docs/adr/0124).
struct BoxView {
  bool closed = false;  // of others
  std::size_t files = 0;
  int lines = 0;
  std::vector<analysis::FolderRow> folders;  // of an open one
};
using Boxes = std::map<std::string, BoxView>;  // by block

struct Model : Outcome {
  std::shared_ptr<const analysis::Snapshot> snap;
  std::shared_ptr<const project::Schema> schema;  // null: a card cannot be read
  std::shared_ptr<const TicketOrder> tickets;     // never null
  std::shared_ptr<const build::Work> work = std::make_shared<const build::Work>();  // never null; empty unless the project is in mode tool
  Request req;
  layout::Graph graph;
  layout::Layout level;
  std::map<std::string, layout::Pos> manual;  // saved positions and sizes of this view
  std::vector<layout::Box> nested;            // groups opened in place: frames and their contents
  std::string layout_key;  // changes when positions must be re-applied
  std::shared_ptr<const Boxes> boxes = std::make_shared<const Boxes>();  // never null
  std::vector<analysis::RunRow> runs;
  std::vector<project::Change> changes;
  std::vector<models::ActiveRun> active;
  std::string card_text, code_text, ticket_text, change_preview;
  std::string view_text;  // what agents see of the selected block, while Request::agent_view asks for it; empty until it is read
  // What the parts of the selected block or group guarantee, of the project when nothing is selected (docs/adr/0095); null:
  // the project has no dictionary of formulas.
  std::shared_ptr<const guarantees::Sheet> formulas;
  bool formulas_come = false;  // they are being read for the first time
  ShopInfo shop;
  ChangeGhost ghost;         // of the selected change
  std::string change_cards;  // its cards before → after (unified diff)
  std::vector<std::string> files;  // code files of the selected block (relative to root)
  bool notes = false;                           // a notes project (project.ksl: lang notes)
  std::shared_ptr<const std::map<std::string, NoteText>> note_texts;  // notes projects: block id → its note
  // The notes assistant (ADR 0039): its proposals (newest first), the selected one's preview (req.change
  // = N-NNNN), and the links to suggest for the selected note (its plain mentions, and of it in others).
  std::vector<agents::NotesProposal> proposals;
  std::string proposal_preview;
  std::vector<edit::Mention> mentions;
  std::string engine;
  double index_ms = 0;
  bool settled = false;     // the project is known as it is: nothing changed on the disk that was not read yet
  std::uint64_t jobs = 0;   // how many of the changes asked for (Worker::save_positions, ...) are in it
  std::uint64_t reading = 0;  // of the project: the same for every level that is shown of it
  std::uint64_t serial = 0;

  [[nodiscard]] const BoxView* box(const std::string& id) const {
    const auto it = boxes->find(id);
    return it == boxes->end() ? nullptr : &it->second;
  }
};

using MakeEdit = std::function<Result<edit::EditOp>(const project::Schema&)>;

class Worker {
 public:
  Worker(fs::path root, project::Config cfg, std::function<void()> wake);
  ~Worker();
  Worker(const Worker&) = delete;
  Worker& operator=(const Worker&) = delete;

  void only_look() { only_looked_at_ = true; }  // before the first request: every edit is refused and says why (docs/adr/0111)
  void set_request(const Request& r);
  [[nodiscard]] std::shared_ptr<const Model> model() const;

  // Edits: build the op (preview shown in the GUI), then confirm or cancel.
  void propose(MakeEdit make);
  void confirm();
  void cancel();
  void undo();
  void approve_change(const std::string& id);
  void reject_change(const std::string& id);
  // Replaces the diff of a pending change (checked like an agent's proposal first).
  void edit_change(const std::string& id, const std::string& diff_text);
  // Writes a ticket edited by hand (parsed, refused while an agent holds it; ADR 0033).
  void save_ticket(const std::string& id, const std::string& text);
  // A model has them once its `jobs` has come to the number returned.
  std::uint64_t save_positions(const std::string& view, std::map<std::string, layout::Pos> pos);
  // Starts the text editor of this computer (ADR 0073), never the desktop's choice for the file.
  void open_in_editor(const std::string& rel_file, int line);
  // Opens a folder of the project in the system file manager (xdg-open): "" = the root.
  void open_folder(const std::string& rel_dir);
  // The folder of a block: its card folder, or the folder of its code for imported blocks.
  void open_block_folder(const std::string& block);
  void reindex();
  void reload_config();
  // Works out RunInfo again (karkas.toml, the schema, the build folder) for the next model.
  void refresh_run();
  // Notes projects (ADR 0038): an edit built and applied at once (no KSL preview; undo keeps it), a
  // note's text saved, links added or removed in a note's text, a new title (links by it follow).
  void apply_now(MakeEdit make);
  void save_note(const std::string& rel_file, std::string text);
  // A link of a note that leads out of the notes (ADR 0040): a web or mail address in the browser, a file
  // (relative to the note `from_file`) in its program; xdg-open, without a shell.
  void open_link(const std::string& from_file, const std::string& href);
  // Files for a note (ADR 0041): one inside the project is linked where it is, one from outside is copied
  // into images/ (an image) or files/ next to the note; an image becomes ![name](path), another file
  // [name](path). The links come back as a NoteInsert.
  void attach_files(const std::string& note_file, std::vector<std::string> paths);
  // The clipboard's image (wl-paste on Wayland, xclip on X11) saved as images/paste-<time>.<ext> next to the
  // note, its link as a NoteInsert; a message when the clipboard holds no image.
  void paste_image(const std::string& note_file);
  void say(std::string message);  // a message for the status bar
  void link_notes(const std::string& src, const std::string& dst);
  void unlink_notes(const std::string& src, const std::string& dst);
  void retitle_note(const std::string& id, const std::string& title);
  void approve_proposal(const std::string& id);
  void reject_proposal(const std::string& id);
  void link_mention(const std::string& src, const std::string& dst);
  // A human looked at guarantees ("G1") of a part ("lib.fse:table"), at the whole part when none is named, and says that they
  // hold for the code as it is (docs/adr/0095).
  void confirm_guarantees(const std::string& part, const std::vector<std::string>& ids);
  // Proposes the change that brings these nodes of the shop; it waits for its approval like any other.
  void take_nodes(const std::vector<std::string>& nodes, const shop::TakeOptions& how);
  void tidy_library();  // the same for the change that takes out ShopInfo::idle
  // Puts a copy of this block of the project among the blocks of the person's own (docs/adr/0113), for every project of theirs.
  void pack_block(const std::string& id);
  // Is the work done: runs `karkas done` of this program beside the window; Model::checking until it has answered.
  void check_done(const fs::path& karkas);
  void accept_border(const std::string& block);  // a piece of old code may behave as it does now (docs/adr/0124); check_done says the rest
  void look_back(const std::string& snapshot);  // what going back to it would take away: Outcome::back
  void go_back(const std::string& snapshot);    // the project as it was then; what is there now is kept as a snapshot too
  // Asks one agent run to stop (its stop file; ADR 0019).
  void stop_run(const fs::path& journal);
  // Saves the rows removed from the bottom panels (.karkas/cleared.json).
  void save_cleared(Cleared c);  // karkas.toml changed (models chosen in the GUI)
  [[nodiscard]] const fs::path& root() const { return root_; }

 private:
  void loop();
  std::uint64_t post(std::function<void()> job);  // its number
  void from_library(std::function<Result<shop::Taken>(const fs::path&, const shop::Catalogue&)> asks);  // a change of the library, on the worker
  void change(std::function<void()> job);         // the same for one that changes the project
  fs::path root_;
  project::Config cfg_;
  std::function<void()> wake_;
  std::thread thread_;
  mutable std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  std::atomic<bool> only_looked_at_ = false;
  bool dirty_ = true;
  bool news_ = false;  // the reader has some
  bool files_changed_ = true;
  Request req_;
  std::deque<std::function<void()>> jobs_;
  std::uint64_t posted_ = 0;
  std::shared_ptr<const Model> model_;

  // worker-thread state
  Reader* reader_ = nullptr;  // of loop()
  std::optional<edit::EditOp> pending_;
  std::string pending_error_;
  std::string preview_;                      // of the pending edit
  std::optional<std::uint64_t> preview_of_;  // the reading it was made after
  std::vector<edit::AppliedEdit> undo_;
  std::string message_;
  std::string ticket_edit_error_;
  std::uint64_t ticket_edit_saved_ = 0;
  RunInfo run_info_;
  std::vector<NoteInsert> inserts_;
  std::uint64_t insert_id_ = 0;
  void push_insert(const std::string& note_file, std::string text);
  Taking took_;
  Packing packed_;
  std::string check_error_;
  Outcome::Back back_;
  struct Check;  // one that goes on; its end is a job. Destroyed before what a job needs
  std::unique_ptr<Check> check_;
  Outcome outcome(std::uint64_t reading);

  // What is worked out once for a reading and a request.
  std::shared_ptr<const guarantees::Sheet> sheet_;
  std::shared_ptr<const guarantees::Book> sheet_of_;
  void show_formulas(Model& m, const std::shared_ptr<const guarantees::Book>& book, bool come);
  std::vector<edit::Mention> mentions_;
  std::shared_ptr<const Reading> mentions_of_;
  std::string mentions_for_;  // the note
  void show_mentions(Model& m, const std::shared_ptr<const Reading>& r);
  struct Chosen {
    std::shared_ptr<const Reading> of;
    std::string id, cards, preview;
    ChangeGhost ghost;
  };
  Chosen chosen_;
  void show_change(Model& m, const std::shared_ptr<const Reading>& r);
  ShopInfo shop_;
  void refresh_shop(bool open, const project::Schema* s);
  std::vector<models::ActiveRun> active_;
  std::uint64_t serial_ = 0;
};

}  // namespace kk::gui
