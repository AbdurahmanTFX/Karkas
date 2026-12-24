#include "kk/gui/terminal.hpp"

#include <vterm.h>

#include <algorithm>
#include <deque>
#include <vector>
#include <utility>

namespace kk::gui {

namespace {

constexpr std::size_t kScrollback = 5000;  // lines kept above the screen

std::uint32_t pack(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
  return 0xFF000000u | (static_cast<std::uint32_t>(b) << 16) | (static_cast<std::uint32_t>(g) << 8) | r;
}

void utf8(std::string& out, char32_t c) {
  if (c < 0x80) {
    out += static_cast<char>(c);
  } else if (c < 0x800) {
    out += static_cast<char>(0xC0 | (c >> 6));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    out += static_cast<char>(0xE0 | (c >> 12));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (c >> 18));
    out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  }
}

VTermModifier mods(TermMods m) {
  int v = VTERM_MOD_NONE;
  if (m.shift) v |= VTERM_MOD_SHIFT;
  if (m.alt) v |= VTERM_MOD_ALT;
  if (m.ctrl) v |= VTERM_MOD_CTRL;
  return static_cast<VTermModifier>(v);
}

}  // namespace

struct Terminal::Impl {
  VTerm* vt = nullptr;
  VTermScreen* screen = nullptr;
  int rows = 24, cols = 80;
  std::string out;
  std::deque<std::vector<TermCell>> back;  // the scrollback, the newest line last
  VTermPos cursor{0, 0};
  bool cursor_on = true;
  bool alt = false;
  int mouse = VTERM_PROP_MOUSE_NONE;
  std::string title, title_part;
  std::uint32_t dfg = 0xFFDDDDDDu, dbg = 0xFF1E1E1Eu;  // the default colors (for reversed text)

  TermCell convert(const VTermScreenCell& c) const {
    TermCell t;
    // The right half of a wide character: libvterm marks it with (uint32_t)-1.
    const bool half = c.chars[0] == static_cast<std::uint32_t>(-1);
    t.ch = c.chars[0] == 0 || half ? U' ' : static_cast<char32_t>(c.chars[0]);
    t.width = half ? 0 : static_cast<std::uint8_t>(std::max<int>(0, c.width));
    t.bold = c.attrs.bold != 0;
    t.italic = c.attrs.italic != 0;
    t.underline = c.attrs.underline != 0;
    t.strike = c.attrs.strike != 0;
    auto color = [&](VTermColor col, bool is_default) -> std::uint32_t {
      if (is_default) return 0;
      vterm_screen_convert_color_to_rgb(screen, &col);
      return pack(col.rgb.red, col.rgb.green, col.rgb.blue);
    };
    t.fg = color(c.fg, VTERM_COLOR_IS_DEFAULT_FG(&c.fg));
    t.bg = color(c.bg, VTERM_COLOR_IS_DEFAULT_BG(&c.bg));
    if (c.attrs.reverse != 0) {  // the default colors swapped are the terminal's own
      const std::uint32_t fg = t.fg == 0 ? dfg : t.fg, bg = t.bg == 0 ? dbg : t.bg;
      t.fg = bg;
      t.bg = fg;
    }
    if (c.attrs.conceal != 0) t.ch = U' ';
    return t;
  }

  // A line of the scrollback back into libvterm's cells (the screen grew taller).
  void restore(const std::vector<TermCell>& line, int n, VTermScreenCell* cells) const {
    VTermColor def_fg, def_bg;
    vterm_state_get_default_colors(vterm_obtain_state(vt), &def_fg, &def_bg);
    for (int i = 0; i < n; ++i) {
      VTermScreenCell& c = cells[i];
      c = VTermScreenCell{};
      c.fg = def_fg;
      c.bg = def_bg;
      c.width = 1;
      if (static_cast<std::size_t>(i) >= line.size()) continue;
      const TermCell& t = line[static_cast<std::size_t>(i)];
      c.chars[0] = t.width == 0 ? static_cast<std::uint32_t>(-1) : static_cast<std::uint32_t>(t.ch);
      c.width = static_cast<char>(t.width == 0 ? 1 : t.width);
      c.attrs.bold = t.bold ? 1 : 0;
      c.attrs.italic = t.italic ? 1 : 0;
      c.attrs.underline = t.underline ? 1 : 0;
      c.attrs.strike = t.strike ? 1 : 0;
      auto put = [](VTermColor& col, std::uint32_t v) {
        if ((v >> 24) == 0xFF) vterm_color_rgb(&col, v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF);
      };
      put(c.fg, t.fg);
      put(c.bg, t.bg);
    }
  }

  static Impl& of(void* user) { return *static_cast<Impl*>(user); }

  static int on_movecursor(VTermPos pos, VTermPos, int visible, void* user) {
    auto& d = of(user);
    d.cursor = pos;
    d.cursor_on = visible != 0;
    return 1;
  }
  static int on_settermprop(VTermProp prop, VTermValue* val, void* user) {
    auto& d = of(user);
    switch (prop) {
      case VTERM_PROP_CURSORVISIBLE: d.cursor_on = val->boolean != 0; break;
      case VTERM_PROP_ALTSCREEN: d.alt = val->boolean != 0; break;
      case VTERM_PROP_MOUSE: d.mouse = val->number; break;
      case VTERM_PROP_TITLE:
        if (val->string.initial) d.title_part.clear();
        d.title_part.append(val->string.str, val->string.len);
        if (val->string.final) d.title = d.title_part;
        break;
      default: break;
    }
    return 1;
  }
  static int on_pushline(int n, const VTermScreenCell* cells, void* user) {
    auto& d = of(user);
    std::vector<TermCell> line;
    line.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) line.push_back(d.convert(cells[i]));
    while (!line.empty() && line.back().ch == U' ' && line.back().bg == 0 && !line.back().underline) line.pop_back();
    d.back.push_back(std::move(line));
    if (d.back.size() > kScrollback) d.back.pop_front();
    return 1;
  }
  static int on_popline(int n, VTermScreenCell* cells, void* user) {
    auto& d = of(user);
    if (d.back.empty()) return 0;
    d.restore(d.back.back(), n, cells);
    d.back.pop_back();
    return 1;
  }
  static int on_sb_clear(void* user) {
    of(user).back.clear();
    return 1;
  }
  static void on_output(const char* s, std::size_t len, void* user) { of(user).out.append(s, len); }
};

namespace {

const VTermScreenCallbacks& callbacks() {
  static const VTermScreenCallbacks cb = [] {
    VTermScreenCallbacks c{};
    c.movecursor = &Terminal::Impl::on_movecursor;
    c.settermprop = &Terminal::Impl::on_settermprop;
    c.sb_pushline = &Terminal::Impl::on_pushline;
    c.sb_popline = &Terminal::Impl::on_popline;
    c.sb_clear = &Terminal::Impl::on_sb_clear;
    return c;
  }();
  return cb;
}

}  // namespace

Terminal::Terminal(int rows, int cols) : d_(std::make_unique<Impl>()) {
  d_->rows = std::max(1, rows);
  d_->cols = std::max(1, cols);
  d_->vt = vterm_new(d_->rows, d_->cols);
  vterm_set_utf8(d_->vt, 1);
  vterm_output_set_callback(d_->vt, &Impl::on_output, d_.get());
  d_->screen = vterm_obtain_screen(d_->vt);
  vterm_screen_set_callbacks(d_->screen, &callbacks(), d_.get());
  vterm_screen_set_damage_merge(d_->screen, VTERM_DAMAGE_SCROLL);
  vterm_screen_enable_altscreen(d_->screen, 1);
  vterm_screen_enable_reflow(d_->screen, true);
  vterm_state_set_bold_highbright(vterm_obtain_state(d_->vt), 1);
  vterm_screen_reset(d_->screen, 1);
}

Terminal::~Terminal() {
  if (d_->vt != nullptr) vterm_free(d_->vt);
}

void Terminal::feed(std::string_view bytes) {
  if (bytes.empty()) return;
  vterm_input_write(d_->vt, bytes.data(), bytes.size());
  vterm_screen_flush_damage(d_->screen);
}

std::string Terminal::output() { return std::exchange(d_->out, std::string()); }

void Terminal::press(TermKey k, TermMods m, int function) {
  VTermKey v = VTERM_KEY_NONE;
  switch (k) {
    case TermKey::Enter: v = VTERM_KEY_ENTER; break;
    case TermKey::Tab: v = VTERM_KEY_TAB; break;
    case TermKey::Backspace: v = VTERM_KEY_BACKSPACE; break;
    case TermKey::Escape: v = VTERM_KEY_ESCAPE; break;
    case TermKey::Up: v = VTERM_KEY_UP; break;
    case TermKey::Down: v = VTERM_KEY_DOWN; break;
    case TermKey::Left: v = VTERM_KEY_LEFT; break;
    case TermKey::Right: v = VTERM_KEY_RIGHT; break;
    case TermKey::Insert: v = VTERM_KEY_INS; break;
    case TermKey::Delete: v = VTERM_KEY_DEL; break;
    case TermKey::Home: v = VTERM_KEY_HOME; break;
    case TermKey::End: v = VTERM_KEY_END; break;
    case TermKey::PageUp: v = VTERM_KEY_PAGEUP; break;
    case TermKey::PageDown: v = VTERM_KEY_PAGEDOWN; break;
    case TermKey::KpEnter: v = VTERM_KEY_KP_ENTER; break;
    case TermKey::F1: v = static_cast<VTermKey>(VTERM_KEY_FUNCTION(std::clamp(function, 1, 12))); break;
  }
  vterm_keyboard_key(d_->vt, v, mods(m));
}

void Terminal::character(char32_t c, TermMods m) {
  // Ctrl with a letter or one of @ [ \ ] ^ _ and space: the control character itself, as every terminal sends it
  // (libvterm sends "CSI u" for Ctrl+I, J, M and [, which shells do not read).
  if (m.ctrl && !m.shift) {
    const char32_t l = c >= U'A' && c <= U'Z' ? c + 32 : c;
    if ((l >= U'a' && l <= U'z') || l == U'@' || l == U'[' || l == U'\\' || l == U']' || l == U'^' || l == U'_' || l == U' ') {
      if (m.alt) d_->out += '\x1b';
      d_->out += static_cast<char>(l == U' ' ? 0 : (l & 0x1F));
      return;
    }
  }
  vterm_keyboard_unichar(d_->vt, static_cast<std::uint32_t>(c), mods(m));
}

void Terminal::set_palette(const std::array<std::uint32_t, 16>& colors) {
  VTermState* state = vterm_obtain_state(d_->vt);
  for (int i = 0; i < 16; ++i) {
    const std::uint32_t v = colors[static_cast<std::size_t>(i)];
    VTermColor col;
    vterm_color_rgb(&col, v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF);
    vterm_state_set_palette_color(state, i, &col);
  }
}

void Terminal::paste(std::string_view text) {
  vterm_keyboard_start_paste(d_->vt);  // ESC [200~ when the program asked for bracketed paste
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
    d_->out += text[i] == '\n' ? '\r' : text[i];
  }
  vterm_keyboard_end_paste(d_->vt);
}

void Terminal::mouse_move(int row, int col, TermMods m) { vterm_mouse_move(d_->vt, row, col, mods(m)); }

void Terminal::mouse_button(int button, bool pressed, TermMods m) { vterm_mouse_button(d_->vt, button, pressed, mods(m)); }

void Terminal::set_size(int rows, int cols) {
  rows = std::max(1, rows);
  cols = std::max(1, cols);
  if (rows == d_->rows && cols == d_->cols) return;
  d_->rows = rows;
  d_->cols = cols;
  vterm_set_size(d_->vt, rows, cols);
  vterm_screen_flush_damage(d_->screen);
}

int Terminal::rows() const { return d_->rows; }
int Terminal::cols() const { return d_->cols; }

TermCell Terminal::cell(int row, int col) const {
  if (col < 0 || col >= d_->cols) return {};
  if (row < 0) {
    const auto n = static_cast<int>(d_->back.size());
    if (-row > n) return {};
    const auto& line = d_->back[static_cast<std::size_t>(n + row)];
    return static_cast<std::size_t>(col) < line.size() ? line[static_cast<std::size_t>(col)] : TermCell{};
  }
  if (row >= d_->rows) return {};
  VTermScreenCell c;
  if (vterm_screen_get_cell(d_->screen, VTermPos{row, col}, &c) == 0) return {};
  return d_->convert(c);
}

int Terminal::scrollback() const { return static_cast<int>(d_->back.size()); }

void Terminal::clear_scrollback() {
  d_->back.clear();
}

std::string Terminal::text(int r0, int c0, int r1, int c1) const {
  if (r1 < r0 || (r1 == r0 && c1 < c0)) {
    std::swap(r0, r1);
    std::swap(c0, c1);
  }
  std::string out;
  for (int r = r0; r <= r1; ++r) {
    std::string line;
    const int from = r == r0 ? std::max(0, c0) : 0;
    const int to = r == r1 ? std::min(d_->cols - 1, c1) : d_->cols - 1;
    for (int c = from; c <= to; ++c) {
      TermCell t = cell(r, c);
      if (t.width == 0) continue;
      utf8(line, t.ch);
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    out += line;
    if (r < r1) out += '\n';
  }
  return out;
}

int Terminal::cursor_row() const { return d_->cursor.row; }
int Terminal::cursor_col() const { return d_->cursor.col; }
bool Terminal::cursor_visible() const { return d_->cursor_on; }
bool Terminal::alt_screen() const { return d_->alt; }
bool Terminal::wants_mouse() const { return d_->mouse != VTERM_PROP_MOUSE_NONE; }
const std::string& Terminal::title() const { return d_->title; }
void Terminal::set_colors(std::uint32_t fg, std::uint32_t bg) {
  d_->dfg = fg | 0xFF000000u;
  d_->dbg = bg | 0xFF000000u;
}

}  // namespace kk::gui
