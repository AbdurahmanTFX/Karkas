#pragma once
// The screen of a terminal (docs/adr/0077): libvterm reads what a program writes (escape sequences of xterm) into
// cells, and turns keys, mouse and paste into the bytes the program expects. No window and no PTY here: the GUI
// feeds it the output of the PTY and sends what output() gives back to the PTY.
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace kk::gui {

struct TermCell {
  char32_t ch = U' ';  // the first character of the cell (combining marks are dropped)
  std::uint32_t fg = 0, bg = 0;  // 0xAABBGGRR as ImGui; 0 = the default color (reversed text has set_colors')
  std::uint8_t width = 1;        // 2: a wide character, the next cell is its right half (width 0)
  bool bold = false, italic = false, underline = false, strike = false;
};

enum class TermKey { Enter, Tab, Backspace, Escape, Up, Down, Left, Right, Insert, Delete, Home, End, PageUp, PageDown, KpEnter, F1 };

struct TermMods {
  bool shift = false, ctrl = false, alt = false;
};

class Terminal {
 public:
  Terminal(int rows, int cols);
  ~Terminal();
  Terminal(const Terminal&) = delete;
  Terminal& operator=(const Terminal&) = delete;

  // What the program wrote.
  void feed(std::string_view bytes);
  // Bytes for the program: the keys, the mouse and the paste encoded, the answers to its questions.
  std::string output();

  void press(TermKey k, TermMods m = {}, int function = 0);  // function: 1..12 with TermKey::F1
  void character(char32_t c, TermMods m = {});
  void paste(std::string_view utf8);
  // Mouse in cells; button 1 left, 2 middle, 3 right, 4 and 5 the wheel.
  void mouse_move(int row, int col, TermMods m = {});
  void mouse_button(int button, bool pressed, TermMods m = {});

  void set_size(int rows, int cols);
  [[nodiscard]] int rows() const;
  [[nodiscard]] int cols() const;

  // A cell of the screen (row 0..rows-1) or, for a row below zero, of the scrollback (-1 the newest line).
  [[nodiscard]] TermCell cell(int row, int col) const;
  [[nodiscard]] int scrollback() const;  // lines kept above the screen
  void clear_scrollback();
  // The text of the cells from (r0, c0) to (r1, c1), rows as cell() counts them; lines end with '\n', trailing
  // spaces dropped.
  [[nodiscard]] std::string text(int r0, int c0, int r1, int c1) const;

  [[nodiscard]] int cursor_row() const;
  [[nodiscard]] int cursor_col() const;
  [[nodiscard]] bool cursor_visible() const;
  [[nodiscard]] bool alt_screen() const;      // a full-screen program (vim, htop, less)
  [[nodiscard]] bool wants_mouse() const;     // the program asked for mouse reports
  [[nodiscard]] const std::string& title() const;
  // The default colors (0xAABBGGRR) of the window: reversed text with default colors is drawn in them.
  void set_colors(std::uint32_t fg, std::uint32_t bg);
  // The 16 colors of the programs (0xAABBGGRR): black, red, green, yellow, blue, magenta, cyan, white, then bright.
  void set_palette(const std::array<std::uint32_t, 16>& colors);

  struct Impl;

 private:
  std::unique_ptr<Impl> d_;
};

}  // namespace kk::gui
