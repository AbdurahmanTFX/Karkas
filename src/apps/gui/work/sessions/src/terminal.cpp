#include "kk/gui/terminal.hpp"

#include <vterm.h>

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <utility>
#include <vector>

namespace kk::gui {

namespace {

constexpr std::size_t kScrollback = 5000;  // lines kept above the screen
constexpr std::size_t kSequence = 1 << 16;  // an escape sequence longer than this is not read
constexpr int kLeastCols = 2;              // libvterm (0.3.3) writes the right half of a wide character behind a single column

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
  bool keep_back = false;                  // a resize in two steps: the scrollback gives no line back
  std::string sequence;                    // an escape sequence that is not complete yet, from its ESC on
  bool too_long = false;                   // it is, and some of it is lost
  std::string glyph;                       // the last bytes of text: the last character ends them
  bool c1_lead = false;                    // the last byte of the program may begin a control character, C2 80 to C2 9F
  bool margins = false;                    // the program has set a part of the screen that scrolls by itself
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
      case VTERM_PROP_ALTSCREEN:
        d.mark(0, false);  // of the screen left now: it is resized too, and set_size reaches only the one in use
        d.alt = val->boolean != 0;
        break;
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
    // Under a full-screen program the shell's screen takes no line back: it has its cursor where it was, and libvterm
    // would leave the mark of a wrapped line in its first row, where only the screen in use can be cleared (set_size).
    if (d.back.empty() || d.keep_back || d.alt) return 0;
    d.restore(d.back.back(), n, cells);
    d.back.pop_back();
    return 1;
  }
  static int on_sb_clear(void* user) {
    of(user).back.clear();
    return 1;
  }
  static void on_output(const char* s, std::size_t len, void* user) { of(user).out.append(s, len); }

  // The row goes on the line above it: the text was wrapped there.
  bool continues(int row) const { return row > 0 && row < rows && vterm_state_get_lineinfo(vterm_obtain_state(vt), row)->continuation != 0; }
  void mark(int row, bool continuation) {  // libvterm has no call for it; the memory is its own, not constant
    const_cast<VTermLineInfo*>(vterm_state_get_lineinfo(vterm_obtain_state(vt), row))->continuation = continuation ? 1 : 0;
  }
  // The cells of a row up to its last character.
  int used(int row) const {
    int n = cols;
    VTermScreenCell c;
    while (n > 0 && vterm_screen_get_cell(screen, VTermPos{row, n - 1}, &c) != 0 && c.chars[0] == 0) --n;
    return n;
  }
  VTermPos cursor_at() const {
    VTermPos at{0, 0};
    vterm_state_get_cursorpos(vterm_obtain_state(vt), &at);
    return at;
  }

  // The line of the cursor is wrapped and, broken anew for `new_cols`, has no room in `new_rows` rows with the lines
  // under it.
  bool outgrows(int new_rows, int new_cols) const {
    const int at = cursor_at().row;
    if (!continues(at) && !continues(at + 1)) return false;
    int need = 0;
    for (int last = rows - 1; last >= 0;) {
      int first = last;
      while (continues(first)) --first;
      const int width = (last - first) * cols + used(last);
      if (width > 0 || need > 0) need += std::max(1, (width + new_cols - 1) / new_cols);  // empty rows at the end take none
      if (first <= at) break;
      last = first - 1;
    }
    return need > new_rows;
  }

  void set_size(int new_rows, int new_cols) {
    // The start of a wrapped line may have left the screen. libvterm (0.3.3) looks for it over the first row, in memory
    // that is not the screen's.
    mark(0, false);
    vterm_set_size(vt, new_rows, new_cols);
    rows = new_rows;
    cols = new_cols;
  }

  void write(std::string_view bytes) { vterm_input_write(vt, bytes.data(), bytes.size()); }
  void go(VTermPos at) { write("\x1b[" + std::to_string(at.row + 1) + ";" + std::to_string(at.col + 1) + "H"); }
  // ESC 8 and CSI ? 1049 l bring back a cursor saved before, maybe on a larger screen: libvterm (0.3.3) puts it where no
  // cell is, writes there and ends the program at the next resize.
  void keep_cursor() {
    const VTermPos at = cursor_at();
    const VTermPos in{std::clamp(at.row, 0, rows - 1), std::clamp(at.col, 0, cols - 1)};
    if (at.row != in.row || at.col != in.col) go(in);
    cursor = in;  // of a cursor it moves back by itself it tells the place before that
  }

  // What a program wrote, in pieces of text and whole escape sequences: some of these libvterm (0.3.3) does not survive.
  void feed(std::string_view bytes) {
    std::string text;
    const auto flush = [&] {
      if (text.empty()) return;
      write(text);
      text.clear();
      keep_cursor();
    };
    for (const char c : bytes) {
      const auto u = static_cast<unsigned char>(c);
      if (c1_lead) {
        c1_lead = false;
        if (u >= 0x80 && u < 0xA0) continue;  // a control character: it has no width, libvterm takes -1 for it
        if (u >= 0xA0 && u < 0xC0) {
          say(text, '\xC2');
          say(text, c);
          continue;
        }
        for (const char part : std::string_view("\xEF\xBF\xBD")) say(text, part);  // U+FFFD, and no half of a character: what comes later would go on with it
      }
      if (u == 0x1B && in_string()) {
        sequence += c;  // ESC \ ends it
      } else if (u == 0x1B) {
        flush();
        sequence = c;
      } else if (sequence.empty()) {
        if (u == 0xC2) c1_lead = true;
        else say(text, c);
      } else if (u == 0x18 || u == 0x1A) {  // it is called off
        sequence.clear();
      } else if (u < 0x20 && !(u == 0x07 && in_string())) {  // it is obeyed inside of a sequence too
        write(std::string_view(&c, 1));
      } else if (u != 0x7F && (u < 0x80 || in_string() || sequence.starts_with("\x1b["))) {  // others say nothing behind an ESC
        if (sequence.ends_with('\x1b') && c != '\\') sequence = '\x1b';  // another sequence, and the string before it is called off
        if (sequence == "\x1b") too_long = false;
        if (sequence.size() > kSequence) {
          sequence.resize(2);
          too_long = true;
        }
        sequence += c;
        if (!complete(c)) continue;
        const auto whole = std::exchange(sequence, std::string());
        if (!too_long) obey(whole);
        keep_cursor();
      }
    }
    flush();
  }

  void say(std::string& text, char c) {
    text += c;
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20 || u == 0x7F) return;
    glyph += c;
    if (glyph.size() > 8) glyph.erase(0, glyph.size() - 4);
  }

  // ESC ] 0 ; title BEL: what follows is a string, up to BEL or ESC \.
  [[nodiscard]] bool in_string() const { return sequence.size() > 1 && std::string_view("]PX^_").contains(sequence[1]); }
  // Does `c`, its last byte, end the sequence? ESC [ 1 ; 2 H, ESC ( 0, ESC 7.
  [[nodiscard]] bool complete(char c) const {
    if (in_string()) return sequence.size() > 2 && (c == '\x07' || sequence.ends_with("\x1b\\"));
    if (sequence.size() > 1 && sequence[1] == '[') return sequence.size() > 2 && c >= 0x40;
    return static_cast<unsigned char>(c) >= 0x30;
  }

  // The last character with its bytes; "" where there is none, or it is not whole.
  [[nodiscard]] std::string last_character() const {
    std::size_t at = glyph.size();
    while (at > 0 && (static_cast<unsigned char>(glyph[at - 1]) & 0xC0) == 0x80) --at;
    if (at == 0) return {};
    const auto lead = static_cast<unsigned char>(glyph[--at]);
    const std::size_t size = lead < 0x80 ? 1 : lead < 0xC2 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF5 ? 4 : 0;
    return size == glyph.size() - at ? glyph.substr(at) : std::string();
  }

  void obey(const std::string& whole) {
    const bool csi = whole.starts_with("\x1b[");
    const bool plain = csi && whole.find_first_not_of("0123456789;:", 2) == whole.size() - 1;  // no ? before, no blank at the end
    if (plain && whole.back() == 'b') {
      // The last character once more, so many times. libvterm never ends where the last one has no width, or there was none.
      const auto times = std::clamp(std::atoi(whole.c_str() + 2), 1, rows * cols);
      const auto one = last_character();
      std::string all;
      for (int i = 0; i < times; ++i) all += one;
      if (!all.empty()) write(all);
      return;
    }
    if (plain && (whole.back() == 'r' || whole.back() == 's')) margins = true;
    if (alt && whole == "\x1b""c") write("\x1b[?1049l");  // a reset leaves the full-screen program's screen shown, and the marks of wrapped lines are read from the other one
    if (alt && whole == "\x1b[!p") {                       // the same; but this one does not leave that screen
      const auto at = cursor_at();
      write("\x1b[r\x1b[s\x1b[?6l\x1b[?69l\x1b[4l\x1b[20l\x1b[?7h\x1b[?1l\x1b[?25h\x1b[?2004l\x1b[?1000l\x1b[?1004l\x1b>\x1b[m\x1b(B\x1b)B\x0f");
      go(at);
      return;
    }
    write(whole);
  }

  // A part of the screen that scrolls by itself ends at a new size, as in xterm: libvterm (0.3.3) keeps its first row, which
  // may lie below the last one then, and writes over memory that is not the screen's.
  void drop_margins() {
    if (!std::exchange(margins, false)) return;
    const auto at = cursor_at();
    write("\x1b[r\x1b[s");
    go(at);
  }

  // libvterm (0.3.3) ends the program when the line of the cursor outgrows the screen and the cursor is in its last row:
  // "screen_resize failed to update cursor position", abort(). So the lines are broken anew on a screen with room for all
  // of them, and that one is cut to its height row by row, without reflow: what is too much goes to the scrollback.
  void resize_outgrown(int new_rows, int new_cols) {
    keep_back = true;
    set_size(std::max(new_rows, rows * ((cols + new_cols - 1) / new_cols)), new_cols);
    std::vector<bool> wrapped;
    for (int r = 0; r < rows; ++r) wrapped.push_back(continues(r));
    const int before = cursor_at().row;
    vterm_screen_enable_reflow(screen, false);
    set_size(new_rows, new_cols);
    vterm_screen_enable_reflow(screen, true);
    // Without reflow every row became a line of its own: the parts of a line are marked as such again, so that they join
    // when there is room.
    const int gone = before - cursor_at().row;
    for (int r = 1; r < rows; ++r) {
      const int was = r + gone;
      mark(r, was > 0 && was < static_cast<int>(wrapped.size()) && wrapped[static_cast<std::size_t>(was)]);
    }
    keep_back = false;
  }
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
  d_->cols = std::max(kLeastCols, cols);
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
  d_->feed(bytes);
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
  cols = std::max(kLeastCols, cols);
  if (rows == d_->rows && cols == d_->cols) return;
  d_->drop_margins();
  if (d_->outgrows(rows, cols)) d_->resize_outgrown(rows, cols);
  else d_->set_size(rows, cols);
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
