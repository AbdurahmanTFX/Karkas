#pragma once
// Text the mouse selects like in a browser (ADR 0021): press and drag — over several pieces of
// one region too —, a double click selects a word, a triple click the whole piece, Shift+click
// extends; Ctrl+C or the context menu copies, Ctrl+A selects everything. A region (the chat
// dialog, the live feed) draws its texts through one TextSelect between begin() and end() every
// frame; the selection is kept as (piece id, byte offset) of its two ends.
#include <imgui.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kk::gui::ui {

// From byte `at` on, the text has this look; sorted by `at`.
struct TextSpan {
  std::size_t at = 0;
  ImU32 color = 0;          // 0: the color of the piece
  ImFont* font = nullptr;   // none: the font of the piece; another one is drawn at its own size
  ImU32 back = 0;           // behind the letters, as code in a sentence has it; 0: nothing
};

// Lines of `text` wrapped at `width` (ImGui's word wrap): [begin, end) byte offsets. A text that
// ends with a line break has no extra empty line (as ImGui draws it). With the fonts of its `spans`, when it has several.
std::vector<std::pair<std::size_t, std::size_t>> wrap_lines(std::string_view text, ImFont* font, float size, float width,
                                                            const std::vector<TextSpan>* spans = nullptr);

// The word around byte `off` (letters, digits, '_', and '.', '-', '/', ':' inside a word, so a
// block id, a ticket or a path is one word).
std::pair<std::size_t, std::size_t> word_at(std::string_view text, std::size_t off);

// KSL colors as ksl_wrapped draws them: directives, records, trail levels, comments, sections.
std::vector<TextSpan> ksl_spans(std::string_view text);

class TextSelect {
 public:
  void begin();
  // The byte of a piece the mouse is on; clicked: pressed and let go there, without selecting anything.
  struct Touch {
    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    std::size_t at = kNone;
    bool clicked = false;
  };
  // A wrapped text at the cursor: as wide as the text wrap position, else the rest of the line.
  Touch text(const char* id, std::string_view text, ImVec4 color, ImFont* font = nullptr, const std::vector<TextSpan>* spans = nullptr);
  // The text drawn next is a cell of a table: of column `column`, with the room between `from` and `to`; a drag begins anywhere in it. What
  // is selected has a tab between the cells of a row; a drag goes to the cell under the mouse, not to the end of the row.
  void cell(std::size_t column, ImVec2 from, ImVec2 to) { cell_ = Cell{column, from, to}; }
  void end();
  void clear();
  // Height of a line in font sizes, for the texts drawn after it (1: set solid, as code; a running text reads
  // better with more).
  void set_leading(float f) { leading_ = f; }
  // The pieces after it are parts of `message` (which outlives the frame): "Copy the whole message" takes all of it. "": each is one.
  void set_message(std::string_view message) { message_ = message; }
  [[nodiscard]] bool has_selection() const {
    return anchor_.piece != 0 && (anchor_.piece != focus_.piece || anchor_.off != focus_.off);
  }
  [[nodiscard]] const std::string& selected() const { return selected_; }  // as of the last frame

 private:
  struct Pos {
    ImGuiID piece = 0;
    std::size_t off = 0;
  };
  struct Cell {
    std::size_t column = 0;
    ImVec2 from, to;
  };
  struct Layout {
    std::size_t hash = 0;
    float width = 0, size = 0;
    ImFont* font = nullptr;
    std::vector<std::pair<std::size_t, std::size_t>> lines;
    float max_w = 0;
    int used = 0;
  };
  const Layout& layout(ImGuiID id, std::string_view text, ImFont* font, float size, float width, const std::vector<TextSpan>* spans);

  Pos anchor_, focus_;
  bool dragging_ = false;
  float leading_ = 1.0f;
  std::string_view message_;
  std::optional<Cell> cell_;  // what the text drawn next is
  // This frame.
  bool inside_ = false;  // between the two ends while the pieces are drawn
  int ends_seen_ = 0;
  int parts_n_ = 0;
  std::string parts_;  // selected text of the pieces drawn so far
  bool pressed_on_text_ = false;
  bool have_target_ = false;
  Pos target_;  // where a drag is now
  ImGuiID first_piece_ = 0, last_piece_ = 0;
  std::size_t last_size_ = 0;
  // Across frames.
  std::string selected_;
  std::string menu_piece_;  // the piece right clicked ("copy the whole message")
  bool open_menu_ = false;
  int frame_ = 0;
  std::unordered_map<ImGuiID, Layout> cache_;
};

}  // namespace kk::gui::ui
