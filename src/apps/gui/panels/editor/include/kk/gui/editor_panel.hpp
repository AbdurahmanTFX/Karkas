#pragma once
// The middle of the window: the schema and the tabs of opened files. The text of a note is edited here, saved after a pause,
// shown rendered or side by side (ADR 0038, 0040, 0041).
#include <imgui.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "kk/base/markdown.hpp"
#include "kk/gui/worker.hpp"

class TextEditor;

namespace kk::gui {

class Canvas;
class ChatPanel;
class LibraryPanel;
class NoteBook;
class State;
class TaskPanel;
class Toolbar;

class EditorPanel {
 public:
  EditorPanel(State& s, NoteBook& book, Canvas& canvas, Toolbar& toolbar, ChatPanel& chat, TaskPanel& task, LibraryPanel& library);
  ~EditorPanel();
  EditorPanel(const EditorPanel&) = delete;
  EditorPanel& operator=(const EditorPanel&) = delete;

  void begin_frame(const Model* m);  // each frame, before anything is drawn
  bool begin_window();               // the middle of the window, behind the tiles (End() always follows)
  void draw(const Model& m);
  void save_notes(bool all);  // edited note tabs: saved after a pause (all: now)

 private:
  // Markdown notes (ADR 0040): a note's tab shows its text, the text rendered, or both side by side; its
  // links lead to notes (a tab), web addresses and files (their programs).
  enum class NoteView { Edit = 0, Split = 1, Preview = 2 };
  struct NotePreview {
    std::vector<base::md::Block> doc;
    bool stale = true;  // the editor's text changed since it was parsed
  };
  void file_header(const Model& m, const std::string& file);  // path and "open in the editor"
  void file_body(const Model& m, const std::string& file);    // the code
  [[nodiscard]] bool note_dirty(const std::string& file) const;
  NoteView note_view_of(const std::string& file);
  void set_note_view(const std::string& file, NoteView v);
  void note_view_buttons(const std::string& file);
  void note_preview(const Model& m, const std::string& file, TextEditor& ed, ImVec2 size);
  void take_files(const Model& m);  // each frame: dropped files, links the worker made

  State& s_;
  NoteBook& book_;
  Canvas& canvas_;
  Toolbar& toolbar_;
  ChatPanel& chat_;
  TaskPanel& task_;
  LibraryPanel& library_;
  std::map<std::string, double> note_edited_at_;        // note file → time of its last edit not saved yet
  std::map<std::string, std::string> note_saved_text_;  // note file → text saved, until the model shows it
  double note_focus_until_ = 0;
  std::map<std::string, NoteView> note_view_;        // note file → how its tab shows it
  std::map<std::string, NotePreview> note_preview_;  // note file → its editor's text, parsed
  std::uint64_t note_insert_seen_ = 0;
  std::map<std::string, std::vector<std::string>> note_pending_insert_;  // note file → links to insert
  std::string note_window_focused_;                                      // the note whose tab had the keyboard this frame
  std::string note_focus_prev_;                                          // ... and the frame before (Ctrl+V asks it)
  std::map<std::string, std::unique_ptr<TextEditor>> editors_;           // per open file
  std::map<std::string, std::string> editor_loaded_;                     // text shown per file
  std::map<std::string, unsigned> editor_colors_;                        // theme::version() each one was colored with
  bool chat_greeted_ = false;                                            // its box got the keyboard when the empty project was opened
};

}  // namespace kk::gui
