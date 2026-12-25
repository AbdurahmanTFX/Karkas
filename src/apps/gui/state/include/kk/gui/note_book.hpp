#pragma once
// The notes of a notes project, by id and by file (ADR 0038, 0040): titles, what a link names and where it leads, the images.
#include <map>
#include <string>

#include "kk/gui/i18n.hpp"
#include "kk/gui/images.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class State;

class NoteBook {
 public:
  explicit NoteBook(State& s);

  void begin_frame() { images_.upload(); }           // the images decoded since the last one (ADR 0041)
  void open(const Model& m, const std::string& id);  // its text in an editor tab
  [[nodiscard]] const NoteText* of(const Model& m, const std::string& id) const;
  [[nodiscard]] std::string id_of_file(const Model& m, const std::string& file) const;
  [[nodiscard]] std::string title(const Model& m, const std::string& id) const;  // a note's title, else the id's last part
  [[nodiscard]] std::string new_id(const Model& m, const std::string& parent, const std::string& title) const;
  [[nodiscard]] MdLinkKind link_kind(const Model& m, const std::string& from_file) const;
  // A link clicked: a note is selected (and opened in a tab when `in_tab`), the rest goes to its program.
  void follow(const Model& m, const std::string& from_file, const MdClick& c, bool in_tab);
  [[nodiscard]] MdImageFn image_fn(const std::string& note_file);

 private:
  // The note a link of note file `from_file` names ("" for none): a [[name]], or a Markdown link's file.
  [[nodiscard]] std::string link_target(const Model& m, const std::string& from_file, const std::string& href, bool wiki) const;

  State& s_;
  // Images of Markdown notes (ADR 0041): decoded in the background, drawn in the views; files dropped on
  // the window and images pasted (Ctrl+V) become links at the editor's cursor.
  ImageCache images_;
  mutable std::map<std::string, std::string> link_cache_;       // "<from>\n<href>\n<wiki>" → the note it names
  mutable const void* link_cache_key_[2] = {nullptr, nullptr};  // the snapshot and note texts it was made of
};

}  // namespace kk::gui
