#include "kk/gui/terminal_panel.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/pty.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/terminal.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

struct TerminalPanel::Console {
  std::unique_ptr<Pty> pty;
  std::unique_ptr<Terminal> term;
  std::string error;   // the shell did not start
  bool ended = false;  // the shell ended: Enter (or the button) starts it again
  int code = -1;
  int scroll = 0;  // lines of the scrollback shown above the screen (0: the screen itself)
  float wheel = 0;  // the part of a notch of the wheel not used yet (touchpads)
  // The selection, in rows as Terminal::cell counts them (below zero: the scrollback).
  bool selecting = false;
  bool selected = false;
  int sr0 = 0, sc0 = 0, sr1 = 0, sc1 = 0;
  int reported = 0;  // the button down, as reported to a program that asked for the mouse
  int last_row = -1, last_col = -1;

  // Starts the shell in the project on a screen of rows x cols; the old one is hung up first.
  void start(State& s, int rows, int cols);
  // The first line: the shell and where it runs, or how it ended; start again and clear at the right.
  void head(State& s);
  // The screen: as many cells as fit.
  void screen(State& s);
  struct Frame;
};

namespace {

float F(int v) { return static_cast<float>(v); }

constexpr std::size_t kFeedPerFrame = 256u * 1024u;  // what the shell wrote is fed in parts: the window stays alive

constexpr std::uint32_t rgb(std::uint32_t hex) { return 0xFF000000u | ((hex & 0xFF) << 16) | (hex & 0xFF00) | ((hex >> 16) & 0xFF); }

// The 16 colors of the programs, as VS Code has them for a dark and for a light window.
constexpr std::array<std::uint32_t, 16> kDarkPalette = {
    rgb(0x000000), rgb(0xCD3131), rgb(0x0DBC79), rgb(0xE5E510), rgb(0x2472C8), rgb(0xBC3FBC), rgb(0x11A8CD), rgb(0xE5E5E5),
    rgb(0x666666), rgb(0xF14C4C), rgb(0x23D18B), rgb(0xF5F543), rgb(0x3B8EEA), rgb(0xD670D6), rgb(0x29B8DB), rgb(0xFFFFFF)};

constexpr std::array<std::uint32_t, 16> kLightPalette = {
    rgb(0x000000), rgb(0xCD3131), rgb(0x00BC00), rgb(0x949800), rgb(0x0451A5), rgb(0xBC05BC), rgb(0x0598BC), rgb(0x555555),
    rgb(0x666666), rgb(0xCD3131), rgb(0x14CE14), rgb(0xB5BA00), rgb(0x0451A5), rgb(0xBC05BC), rgb(0x0598BC), rgb(0xA5A5A5)};

int utf8(char* out, char32_t c) {
  if (c < 0x80) {
    out[0] = static_cast<char>(c);
    return 1;
  }
  if (c < 0x800) {
    out[0] = static_cast<char>(0xC0 | (c >> 6));
    out[1] = static_cast<char>(0x80 | (c & 0x3F));
    return 2;
  }
  if (c < 0x10000) {
    out[0] = static_cast<char>(0xE0 | (c >> 12));
    out[1] = static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out[2] = static_cast<char>(0x80 | (c & 0x3F));
    return 3;
  }
  out[0] = static_cast<char>(0xF0 | (c >> 18));
  out[1] = static_cast<char>(0x80 | ((c >> 12) & 0x3F));
  out[2] = static_cast<char>(0x80 | ((c >> 6) & 0x3F));
  out[3] = static_cast<char>(0x80 | (c & 0x3F));
  return 4;
}

// Lines and blocks drawn into the cell itself (frames of mc and htop, bars of graphs): a glyph of the font would leave
// gaps between the lines of the terminal. False for any other character.
bool draw_box(ImDrawList* dl, char32_t ch, ImVec2 p, float w, float h, ImU32 col) {
  const float cx = std::floor(p.x + w * 0.5f), cy = std::floor(p.y + h * 0.5f);
  const float t = std::max(1.0f, std::floor(w / 8.0f));
  if (ch >= 0x2580 && ch <= 0x259F) {  // block elements
    auto rect = [&](float x0, float y0, float x1, float y1, float a = 1.0f) {
      dl->AddRectFilled(ImVec2(p.x + w * x0, p.y + h * y0), ImVec2(p.x + w * x1, p.y + h * y1), a < 1.0f ? theme::with_alpha(col, a) : col);
    };
    switch (ch) {
      case 0x2580: rect(0, 0, 1, 0.5f); return true;
      case 0x2588: rect(0, 0, 1, 1); return true;
      case 0x258C: rect(0, 0, 0.5f, 1); return true;
      case 0x2590: rect(0.5f, 0, 1, 1); return true;
      case 0x2591: rect(0, 0, 1, 1, 0.25f); return true;
      case 0x2592: rect(0, 0, 1, 1, 0.5f); return true;
      case 0x2593: rect(0, 0, 1, 1, 0.75f); return true;
      case 0x2594: rect(0, 0, 1, 0.125f); return true;
      case 0x2595: rect(0.875f, 0, 1, 1); return true;
      default: break;
    }
    if (ch >= 0x2581 && ch <= 0x2587) {  // lower eighths
      rect(0, 1.0f - static_cast<float>(ch - 0x2580) / 8.0f, 1, 1);
      return true;
    }
    if (ch >= 0x2589 && ch <= 0x258F) {  // left eighths
      rect(0, 0, static_cast<float>(0x2590 - ch) / 8.0f, 1);
      return true;
    }
    return false;
  }
  if (ch < 0x2500 || ch > 0x257F) return false;
  // Which arms the line has (left, right, up, down) and how thick: 1 light, 2 heavy or double.
  int l = 0, r = 0, u = 0, d = 0;
  switch (ch) {
    case 0x2500: l = r = 1; break;
    case 0x2501: case 0x2550: l = r = 2; break;
    case 0x2502: u = d = 1; break;
    case 0x2503: case 0x2551: u = d = 2; break;
    case 0x250C: case 0x256D: r = d = 1; break;
    case 0x250F: case 0x2554: r = d = 2; break;
    case 0x2510: case 0x256E: l = d = 1; break;
    case 0x2513: case 0x2557: l = d = 2; break;
    case 0x2514: case 0x2570: u = r = 1; break;
    case 0x2517: case 0x255A: u = r = 2; break;
    case 0x2518: case 0x256F: u = l = 1; break;
    case 0x251B: case 0x255D: u = l = 2; break;
    case 0x251C: u = d = r = 1; break;
    case 0x2523: case 0x2560: u = d = r = 2; break;
    case 0x2524: u = d = l = 1; break;
    case 0x252B: case 0x2563: u = d = l = 2; break;
    case 0x252C: l = r = d = 1; break;
    case 0x2533: case 0x2566: l = r = d = 2; break;
    case 0x2534: l = r = u = 1; break;
    case 0x253B: case 0x2569: l = r = u = 2; break;
    case 0x253C: l = r = u = d = 1; break;
    case 0x254B: case 0x256C: l = r = u = d = 2; break;
    case 0x2574: l = 1; break;
    case 0x2575: u = 1; break;
    case 0x2576: r = 1; break;
    case 0x2577: d = 1; break;
    default: return false;
  }
  // The vertical and the horizontal stroke; each arm runs from the edge of the cell over the middle, so they join.
  const float vw = std::max(u, d) == 2 ? 2 * t : t, hw = std::max(l, r) == 2 ? 2 * t : t;
  const float vx0 = cx - std::floor(vw / 2), vx1 = vx0 + vw;
  const float hy0 = cy - std::floor(hw / 2), hy1 = hy0 + hw;
  const bool vertical = u != 0 || d != 0, horizontal = l != 0 || r != 0;
  auto rect = [&](float x0, float y0, float x1, float y1) { dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col); };
  if (l != 0) rect(p.x, hy0, vertical ? vx1 : cx, hy1);
  if (r != 0) rect(vertical ? vx0 : cx, hy0, p.x + w, hy1);
  if (u != 0) rect(vx0, p.y, vx1, horizontal ? hy1 : cy);
  if (d != 0) rect(vx0, horizontal ? hy0 : cy, vx1, p.y + h);
  return true;
}

bool in_selection(int r, int c, int r0, int c0, int r1, int c1) {
  if (r1 < r0 || (r1 == r0 && c1 < c0)) {
    std::swap(r0, r1);
    std::swap(c0, c1);
  }
  if (r < r0 || r > r1) return false;
  if (r == r0 && c < c0) return false;
  if (r == r1 && c > c1) return false;
  return true;
}

}  // namespace

void TerminalPanel::ConsoleGone::operator()(Console* c) const { delete c; }

void TerminalPanel::open() {
  if (!s_.settings.show_bottom) {
    s_.settings.show_bottom = true;
    s_.settings_changed();
  }
  s_.ask.bottom_tab = "terminal";
  s_.ask.terminal = true;
}

void TerminalPanel::pump() {
  if (!console_ || !console_->pty || !console_->term) return;
  auto& c = *console_;
  const int before = c.term->scrollback();
  if (std::string got = c.pty->read(kFeedPerFrame); !got.empty()) c.term->feed(got);
  if (c.pty->has_output() && s_.wake) s_.wake();  // more waits: the next frame takes it
  // Looking at the scrollback: what was shown stays in its place while lines come.
  if (c.scroll > 0) c.scroll = std::clamp(c.scroll + c.term->scrollback() - before, 0, c.term->scrollback());
  if (std::string out = c.term->output(); !out.empty()) c.pty->write(out);
  if (!c.ended && c.pty->ended()) {
    c.ended = true;
    c.code = c.pty->exit_code();
  }
}

// One frame of the shell's screen: the keys and the mouse it takes, the cells it draws.
struct TerminalPanel::Console::Frame {
  Frame(Console& console, ImVec2 origin, float cell_w, float line_h, int rows_n, int cols_n, bool over, bool has_keys)
      : c(console),
        t(*console.term),
        io(ImGui::GetIO()),
        mods{.shift = io.KeyShift, .ctrl = io.KeyCtrl, .alt = io.KeyAlt},
        p0(origin),
        cw(cell_w),
        lh(line_h),
        rows(rows_n),
        cols(cols_n),
        hovered(over),
        focused(has_keys) {}

  Console& c;
  Terminal& t;
  ImGuiIO& io;
  const TermMods mods;
  const ImVec2 p0;  // the top left of the cells
  const float cw;
  const float lh;
  const int rows;
  const int cols;
  const bool hovered;
  const bool focused;
  bool restart = false;  // after this frame is drawn: `t` is used to its end

  void bottom() {  // the human types: the screen is shown again, the selection goes
    c.scroll = 0;
    c.selected = false;
  }
  void copy() {
    if (c.selected) ImGui::SetClipboardText(t.text(c.sr0, c.sc0, c.sr1, c.sc1).c_str());
  }
  void paste() {
    if (const char* text = ImGui::GetClipboardText(); text != nullptr && *text != '\0' && c.pty && !c.ended) {
      t.paste(text);
      bottom();
    }
  }
  std::pair<int, int> cell_at(ImVec2 p) const {
    const int col = std::clamp(static_cast<int>((p.x - p0.x) / cw), 0, cols - 1);
    const int row = std::clamp(static_cast<int>((p.y - p0.y) / lh), 0, rows - 1);
    return std::pair{row, col};
  }

  // The keys while the terminal has the keyboard: its own (copy, paste, the history), the rest to the shell.
  void take_keys() {
    if (!focused) return;
    keys::terminal_has_keys();
    if (c.ended && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
      restart = true;
    } else if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
      copy();
    } else if ((io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V, false)) ||
               (io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Insert, false))) {
      paste();
    } else if (io.KeyShift && !t.alt_screen() && (ImGui::IsKeyPressed(ImGuiKey_PageUp) || ImGui::IsKeyPressed(ImGuiKey_PageDown))) {
      const int step = ImGui::IsKeyPressed(ImGuiKey_PageUp) ? rows - 1 : -(rows - 1);
      c.scroll = std::clamp(c.scroll + step, 0, t.scrollback());
    } else if (c.pty && !c.ended) {
      send_keys();
    }
  }

  void send_keys() {
    bool sent = false;
    static constexpr std::array<std::pair<ImGuiKey, TermKey>, 15> kKeys = {{{ImGuiKey_Enter, TermKey::Enter},
                                                                             {ImGuiKey_KeypadEnter, TermKey::KpEnter},
                                                                             {ImGuiKey_Tab, TermKey::Tab},
                                                                             {ImGuiKey_Backspace, TermKey::Backspace},
                                                                             {ImGuiKey_Escape, TermKey::Escape},
                                                                             {ImGuiKey_UpArrow, TermKey::Up},
                                                                             {ImGuiKey_DownArrow, TermKey::Down},
                                                                             {ImGuiKey_LeftArrow, TermKey::Left},
                                                                             {ImGuiKey_RightArrow, TermKey::Right},
                                                                             {ImGuiKey_Insert, TermKey::Insert},
                                                                             {ImGuiKey_Delete, TermKey::Delete},
                                                                             {ImGuiKey_Home, TermKey::Home},
                                                                             {ImGuiKey_End, TermKey::End},
                                                                             {ImGuiKey_PageUp, TermKey::PageUp},
                                                                             {ImGuiKey_PageDown, TermKey::PageDown}}};
    for (const auto& [k, tk] : kKeys) {
      if (ImGui::IsKeyPressed(k)) {
        t.press(tk, mods);
        sent = true;
      }
    }
    for (int f = 0; f < 12; ++f) {
      if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_F1 + f))) {
        t.press(TermKey::F1, mods, f + 1);
        sent = true;
      }
    }
    // Ctrl or Alt with a key gives no character: the key itself says which. Ctrl+Alt is AltGr on Windows: its
    // characters come as text.
    const bool altgr = io.KeyCtrl && io.KeyAlt;
    if ((io.KeyCtrl || io.KeyAlt) && !altgr && !(io.KeyCtrl && io.KeyShift)) {
      for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k) {
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(k))) {
          const char32_t letter = static_cast<char32_t>((io.KeyShift ? U'A' : U'a') + (k - ImGuiKey_A));
          t.character(letter, {.shift = false, .ctrl = io.KeyCtrl, .alt = io.KeyAlt});
          sent = true;
        }
      }
      for (int k = ImGuiKey_0; k <= ImGuiKey_9; ++k) {
        if (io.KeyAlt && ImGui::IsKeyPressed(static_cast<ImGuiKey>(k))) {
          t.character(static_cast<char32_t>(U'0' + (k - ImGuiKey_0)), {.alt = true});
          sent = true;
        }
      }
      static constexpr std::array<std::pair<ImGuiKey, char32_t>, 6> kPunct = {{{ImGuiKey_Space, U' '},
                                                                               {ImGuiKey_LeftBracket, U'['},
                                                                               {ImGuiKey_RightBracket, U']'},
                                                                               {ImGuiKey_Backslash, U'\\'},
                                                                               {ImGuiKey_Period, U'.'},
                                                                               {ImGuiKey_Slash, U'/'}}};
      for (const auto& [k, ch] : kPunct) {
        if (ImGui::IsKeyPressed(k)) {
          t.character(ch, {.ctrl = io.KeyCtrl, .alt = io.KeyAlt});
          sent = true;
        }
      }
    }
    for (const ImWchar ch : io.InputQueueCharacters) {
      if (ch >= 0x20 && ch != 0x7F) {
        t.character(static_cast<char32_t>(ch));
        sent = true;
      }
    }
    if (sent) bottom();
  }

  // The mouse: to a program that asked for it, else the wheel scrolls the history and the left button selects.
  void take_mouse() {
    const bool report = t.wants_mouse() && !io.KeyShift && c.scroll == 0 && c.pty && !c.ended;
    if (hovered && io.MouseWheel != 0) wheel(report);
    if (report) report_mouse();
    else select();
  }

  void wheel(bool report) {
    c.wheel += io.MouseWheel;
    const int notches = static_cast<int>(c.wheel);
    c.wheel -= static_cast<float>(notches);
    if (notches == 0) return;
    if (report) {
      auto [row, col] = cell_at(io.MousePos);
      t.mouse_move(row, col, mods);
      for (int i = 0; i < std::abs(notches); ++i) t.mouse_button(notches > 0 ? 4 : 5, true, mods);
    } else if (t.alt_screen() && c.pty && !c.ended) {  // less and man scroll by the arrows
      for (int i = 0; i < 3 * std::abs(notches); ++i) t.press(notches > 0 ? TermKey::Up : TermKey::Down);
    } else {
      c.scroll = std::clamp(c.scroll + 3 * notches, 0, t.scrollback());
    }
  }

  void report_mouse() {
    auto [row, col] = cell_at(io.MousePos);
    for (int b = 0; b < 3; ++b) {
      const int button = b == 0 ? 1 : b == 1 ? 3 : 2;  // ImGui: left, right, middle
      if (hovered && ImGui::IsMouseClicked(b)) {
        t.mouse_move(row, col, mods);
        t.mouse_button(button, true, mods);
        c.reported = button;
      }
      if (c.reported == button && ImGui::IsMouseReleased(b)) {
        t.mouse_move(row, col, mods);
        t.mouse_button(button, false, mods);
        c.reported = 0;
      }
    }
    if ((hovered || c.reported != 0) && (row != c.last_row || col != c.last_col)) t.mouse_move(row, col, mods);
    c.last_row = row;
    c.last_col = col;
  }

  // Selection: drag with the left button; a double click takes a word. The right button opens the menu, the middle
  // one pastes.
  void select() {
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      auto [row, col] = cell_at(io.MousePos);
      c.sr0 = c.sr1 = row - c.scroll;
      c.sc0 = c.sc1 = col;
      c.selecting = true;
      c.selected = false;
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        auto word = [&](int cc) { return t.cell(c.sr0, cc).ch != U' '; };
        if (word(col)) {
          while (c.sc0 > 0 && word(c.sc0 - 1)) --c.sc0;
          while (c.sc1 < cols - 1 && word(c.sc1 + 1)) ++c.sc1;
          c.selected = true;
          c.selecting = false;
        }
      }
    }
    if (c.selecting) {
      if (io.MousePos.y < p0.y) c.scroll = std::min(c.scroll + 1, t.scrollback());  // dragged above: the history comes
      if (io.MousePos.y > p0.y + F(rows) * lh) c.scroll = std::max(c.scroll - 1, 0);
      auto [row, col] = cell_at(io.MousePos);
      c.sr1 = row - c.scroll;
      c.sc1 = col;
      if (c.sr1 != c.sr0 || c.sc1 != c.sc0) c.selected = true;
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) c.selecting = false;
    }
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("##term_menu");
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) paste();
  }

  void menu() {
    if (!ImGui::BeginPopup("##term_menu")) return;
    if (ImGui::MenuItem(with_icon(Icon::Copy, tr("Copy")).c_str(), "Ctrl+Shift+C", false, c.selected)) copy();
    if (ImGui::MenuItem(with_icon(Icon::Files, tr("Paste")).c_str(), "Ctrl+Shift+V", false, c.pty && !c.ended)) paste();
    if (ImGui::MenuItem(with_icon(Icon::CheckCircle, tr("Select all")).c_str())) {
      c.sr0 = -t.scrollback();
      c.sc0 = 0;
      c.sr1 = rows - 1;
      c.sc1 = cols - 1;
      c.selected = true;
    }
    ImGui::Separator();
    if (ImGui::MenuItem(with_icon(Icon::Trash, tr("Clear the terminal")).c_str())) {
      t.clear_scrollback();
      c.scroll = 0;
      if (c.pty && !c.ended) c.pty->write("\x0c");
    }
    if (ImGui::MenuItem(with_icon(Icon::Refresh, tr("Start the shell again")).c_str())) restart = true;
    ImGui::EndPopup();
  }

  // The cells of the rows shown: grounds in runs of one color, then the characters.
  void draw_cells(ImDrawList* dl, ImFont* font, float size, float ty) const {
    const ImU32 sel_bg = theme::with_alpha(theme::kAccentSoft, 0.35f);
    std::vector<TermCell> line(static_cast<std::size_t>(cols));
    for (int v = 0; v < rows; ++v) {
      const int r = v - c.scroll;
      const float y = p0.y + static_cast<float>(v) * lh;
      for (int col = 0; col < cols; ++col) line[static_cast<std::size_t>(col)] = t.cell(r, col);
      for (int col = 0; col < cols;) {
        auto ground = [&](int k) {
          if (c.selected && in_selection(r, k, c.sr0, c.sc0, c.sr1, c.sc1)) return sel_bg;
          return static_cast<ImU32>(line[static_cast<std::size_t>(k)].bg);
        };
        const ImU32 bg = ground(col);
        int end = col + 1;
        while (end < cols && ground(end) == bg) ++end;
        if (bg != 0) dl->AddRectFilled(ImVec2(p0.x + F(col) * cw, y), ImVec2(p0.x + F(end) * cw, y + lh), bg);
        col = end;
      }
      for (int col = 0; col < cols; ++col) {
        const TermCell& cell = line[static_cast<std::size_t>(col)];
        if (cell.width == 0) continue;
        const ImU32 fg = cell.fg != 0 ? static_cast<ImU32>(cell.fg) : theme::kText;
        const ImVec2 at(p0.x + F(col) * cw, y);
        if (cell.ch != U' ' && !draw_box(dl, cell.ch, at, cw * F(cell.width), lh, fg)) {
          char buf[4];
          const int n = utf8(buf, cell.ch);
          dl->AddText(font, size, ImVec2(at.x, at.y + ty), fg, buf, buf + n);
          if (cell.bold) dl->AddText(font, size, ImVec2(at.x + 0.7f, at.y + ty), fg, buf, buf + n);  // no bold mono font: drawn twice
        }
        if (cell.underline) dl->AddLine(ImVec2(at.x, y + lh - 2), ImVec2(at.x + cw * F(cell.width), y + lh - 2), fg);
        if (cell.strike) dl->AddLine(ImVec2(at.x, y + lh * 0.55f), ImVec2(at.x + cw * F(cell.width), y + lh * 0.55f), fg);
      }
    }
  }

  // The cursor: a block while the terminal has the keyboard, a frame while it has not.
  void draw_cursor(ImDrawList* dl, ImFont* font, float size, float ty) const {
    if (c.scroll != 0 || !t.cursor_visible() || c.ended || t.cursor_row() >= rows) return;
    const ImVec2 a(p0.x + F(t.cursor_col()) * cw, p0.y + F(t.cursor_row()) * lh);
    const TermCell under = t.cell(t.cursor_row(), t.cursor_col());
    const float w = cw * F(std::max<int>(1, under.width));
    if (focused) {
      dl->AddRectFilled(a, ImVec2(a.x + w, a.y + lh), theme::kText);
      if (under.ch != U' ') {
        char buf[4];
        const int n = utf8(buf, under.ch);
        dl->AddText(font, size, ImVec2(a.x, a.y + ty), theme::kEditorBg, buf, buf + n);
      }
    } else {
      dl->AddRect(a, ImVec2(a.x + w, a.y + lh), theme::with_alpha(theme::kText, 0.7f));
    }
  }

  // Looking at the history: how far up, and the way back.
  void draw_history(ImDrawList* dl) const {
    if (c.scroll <= 0) return;
    const std::string up = fmt::format(fmt::runtime(tr("{} lines up · Shift+PgDn")), c.scroll);
    const ImVec2 ts = ImGui::CalcTextSize(up.c_str());
    const ImVec2 at(p0.x + F(cols) * cw - ts.x - 10, p0.y + 4);
    dl->AddRectFilled(ImVec2(at.x - 6, at.y - 2), ImVec2(at.x + ts.x + 6, at.y + ts.y + 2), theme::kCardBg, 4.0f);
    dl->AddText(at, theme::kTextMuted, up.c_str());
  }

  void run() {
    t.set_colors(theme::kText, theme::kEditorBg);
    t.set_palette(theme::light() ? kLightPalette : kDarkPalette);
    take_keys();
    take_mouse();
    menu();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    const float ty = std::floor((lh - size) * 0.5f);
    draw_cells(dl, font, size, ty);
    draw_cursor(dl, font, size, ty);
    draw_history(dl);
  }
};

void TerminalPanel::Console::start(State& s, int rows, int cols) {
  pty.reset();  // the old shell is hung up first
  term = std::make_unique<Terminal>(rows, cols);
  error.clear();
  ended = false;
  code = -1;
  scroll = 0;
  selected = selecting = false;
  auto p = Pty::start({.cwd = s.root, .argv = {}, .env = {}, .rows = rows, .cols = cols, .wake = s.wake});
  if (p) {
    pty = std::move(*p);
  } else {
    error = p.error().message;
    term.reset();
  }
}

void TerminalPanel::Console::head(State& s) {
  ImGui::AlignTextToFramePadding();
  const std::string shell = pty ? std::filesystem::path(pty->program()).filename().string() : std::filesystem::path(default_shell()).filename().string();
  std::string text;
  ImU32 color = theme::kTextMuted;
  if (!error.empty()) {
    text = error;
    color = theme::kRed;
  } else if (ended) {
    text = fmt::format(fmt::runtime(tr("{} ended (code {}): Enter starts it again")), shell, code);
    color = theme::kYellow;
  } else {
    const std::string title = term ? term->title() : std::string();
    text = shell + " · " + (title.empty() ? s.root.string() : title);
  }
  const float right = ui::icon_button_width(Icon::Refresh, nullptr) + ui::icon_button_width(Icon::Trash, nullptr) + 8;
  const std::string shown = ui::ellipsize(text, ImGui::GetContentRegionAvail().x - right);
  ImGui::TextColored(theme::col(color), "%s", shown.c_str());
  if (shown != text && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text.c_str());
  ui::same_line_right(right);
  if (ui::icon_button("term_restart", Icon::Refresh, tr("Start the shell again"))) {
    pty.reset();
    term.reset();
    s.ask.terminal = true;
  }
  ImGui::SameLine(0, 4);
  if (ui::icon_button("term_clear", Icon::Trash, tr("Clear the terminal")) && term) {
    term->clear_scrollback();
    scroll = 0;
    if (pty && !ended) pty->write("\x0c");  // Ctrl+L: the shell draws its prompt at the top
    s.ask.terminal = true;
  }
}

void TerminalPanel::Console::screen(State& s) {
  ImGui::PushFont(theme::mono_font());
  const float cw = std::max(1.0f, ImGui::CalcTextSize("M").x);
  const float lh = std::floor(ImGui::GetFontSize() * 1.25f);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 4));
  const bool shown = ImGui::BeginChild("##screen", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding,
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove);
  ImGui::PopStyleVar();
  if (shown) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const int cols = std::max(2, static_cast<int>(avail.x / cw));
    const int rows = std::max(1, static_cast<int>(avail.y / lh));
    if (!term && error.empty()) start(s, rows, cols);
    if (term && (term->rows() != rows || term->cols() != cols)) {
      term->set_size(rows, cols);
      if (pty) pty->set_size(rows, cols);
      scroll = std::min(scroll, term->scrollback());
    }
    if (s.ask.terminal) {
      ImGui::SetWindowFocus();
      s.ask.terminal = false;
    }
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##cells", ImVec2(F(cols) * cw, F(rows) * lh),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const bool focused = ImGui::IsWindowFocused();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (term) {
      Frame frame(*this, p0, cw, lh, rows, cols, hovered, focused);
      frame.run();
      if (frame.restart) start(s, rows, cols);
    } else if (!error.empty()) {
      if (ui::primary_button(with_icon(Icon::Refresh, tr("Start the shell again")))) error.clear();
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

void TerminalPanel::draw(const Model&) {
  if (!console_) console_.reset(new Console());
  console_->head(s_);
  console_->screen(s_);
}

}  // namespace kk::gui
