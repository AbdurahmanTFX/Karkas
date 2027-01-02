#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

#include "kk/gui/pty.hpp"
#include "kk/gui/terminal.hpp"

using namespace kk;

TEST_CASE("terminal: text, colors and the cursor of what a program wrote") {
  gui::Terminal t(5, 20);
  t.feed("hi \x1b[31mred\x1b[0m\r\n\x1b[1;44mX");
  CHECK(t.text(0, 0, 0, 19) == "hi red");
  CHECK(t.cell(0, 0).fg == 0);  // the default color
  CHECK(t.cell(0, 3).fg != 0);  // red
  CHECK((t.cell(0, 3).fg & 0xFF) > 0x80);
  CHECK(t.cell(1, 0).bold);
  CHECK(t.cell(1, 0).bg != 0);
  CHECK(t.cursor_row() == 1);
  CHECK(t.cursor_col() == 1);
}

TEST_CASE("terminal: lines that leave the screen go to the scrollback, and back when it grows") {
  gui::Terminal t(3, 10);
  t.feed("one\r\ntwo\r\nthree\r\nfour\r\nfive");
  CHECK(t.scrollback() == 2);
  CHECK(t.text(-2, 0, -2, 9) == "one");
  CHECK(t.text(-1, 0, -1, 9) == "two");
  CHECK(t.text(0, 0, 2, 9) == "three\nfour\nfive");
  t.set_size(5, 10);
  CHECK(t.scrollback() == 0);
  CHECK(t.text(0, 0, 0, 9) == "one");
  t.feed("\x1b[3J");  // the program clears the scrollback
  t.clear_scrollback();
  CHECK(t.scrollback() == 0);
}

namespace {

// Everything the terminal holds, the scrollback too, without the ends of lines: what a line broken anew must not lose.
std::string all_text(const gui::Terminal& t) {
  std::string out = t.text(-t.scrollback(), 0, t.rows() - 1, t.cols() - 1);
  std::erase(out, '\n');
  return out;
}

}  // namespace

// The panel of the terminal gets narrow when the chat or the shop beside it is widened. libvterm 0.3.3 ended the program
// (abort) when the cursor stood in the last row of a wrapped line that has more rows at the new size than the screen.
TEST_CASE("terminal: a wrapped line that no longer fits the screen is no crash, and its text stays") {
  const std::string typed = "$ 0123456789abcdefghijklmnopqrstuvwxyz";  // 38 characters
  gui::Terminal t(4, 20);
  SUBCASE("narrower step by step, as the edge of a panel is pulled") {
    t.feed("before\r\n" + typed);
    for (int cols = 19; cols >= 2; --cols) {
      CAPTURE(cols);
      t.set_size(4, cols);
      std::string shown = t.text(0, 0, 3, cols - 1);
      std::erase(shown, '\n');
      CHECK(("before" + typed).ends_with(shown));
      CHECK(shown.size() > std::min(typed.size() - 1, static_cast<std::size_t>(3 * cols)));  // the whole line, or all rows full of it
      CHECK(t.text(t.cursor_row(), 0, t.cursor_row(), cols - 1).ends_with('z'));
      CHECK(t.cursor_col() < cols);
    }
  }
  SUBCASE("in one step, and wide again") {
    t.feed("before\r\n" + typed);
    t.set_size(4, 5);
    CHECK(all_text(t) == "before" + typed);
    CHECK(t.text(0, 0, 3, 4) == "ijklm\nnopqr\nstuvw\nxyz");
    t.set_size(4, 20);
    CHECK(t.text(3, 0, 3, 19) == "ijklmnopqrstuvwxyz");  // one line again
    t.feed("!");
    CHECK(t.text(3, 0, 3, 19) == "ijklmnopqrstuvwxyz!");
  }
  SUBCASE("lower only") {
    t.feed(typed);
    t.set_size(1, 20);
    CHECK(t.text(0, 0, 0, 19) == typed.substr(20));
    CHECK(t.text(-1, 0, -1, 19) == typed.substr(0, 20));
    CHECK(t.cursor_row() == 0);
    CHECK(t.cursor_col() == 18);
  }
  SUBCASE("in a full-screen program: the screen of the shell stays too") {
    t.feed("shell\r\n\x1b[?1049h\x1b[H" + typed);
    t.set_size(4, 5);
    CHECK(t.alt_screen());
    CHECK(t.text(3, 0, 3, 4) == "xyz");
    t.feed("\x1b[?1049l");
    CHECK(t.text(0, 0, 0, 4) == "shell");
  }
}

// libvterm 0.3.3 looked for the start of such a line over the first row, in memory that is not the screen's.
TEST_CASE("terminal: a wrapped line whose start has left the screen is broken anew from the first row on") {
  gui::Terminal t(4, 10);
  t.feed("0123456789abcdefghijklmnopqrstuvwxyz\r\n$ ");
  REQUIRE(t.text(0, 0, 0, 9) == "abcdefghij");
  SUBCASE("in the screen in use") {
    t.set_size(4, 13);
    CHECK(t.text(1, 0, 3, 12) == "abcdefghijklm\nnopqrstuvwxyz\n$");
  }
  SUBCASE("in the shell's screen under a full-screen program") {
    t.feed("\x1b[?1049h");
    t.set_size(4, 13);
    t.feed("\x1b[?1049l");
    CHECK(t.text(0, 0, 2, 12) == "abcdefghijklm\nnopqrstuvwxyz\n$");
  }
}

// libvterm 0.3.3 put it outside the screen, and ended the program when the terminal was widened again.
TEST_CASE("terminal: a cursor saved on a larger screen comes back inside this one") {
  gui::Terminal t(6, 31);
  t.feed("\x1b[3;31H\x1b""7");
  t.set_size(6, 2);
  SUBCASE("the sequence in one piece") { t.feed("abcde\x1b""8"); }
  SUBCASE("the sequence in two pieces") {
    t.feed("abcde\x1b");
    t.feed("8");
  }
  CHECK(t.cursor_row() == 2);
  CHECK(t.cursor_col() == 1);
  t.set_size(6, 32);
  CHECK(t.cursor_row() < 6);
  CHECK(t.text(0, 0, 5, 31).find("abcde") != std::string::npos);
}

// Each of these ended the window, or stopped it for good, in libvterm 0.3.3 (T-0017).
TEST_CASE("terminal: a part that scrolls by itself ends where the terminal is made lower than it") {
  gui::Terminal t(20, 80);
  t.feed("first\x1b[12;18r\x1b[18;1H$ ");
  t.set_size(6, 80);
  CHECK(t.cursor_row() == 5);
  CHECK(t.cursor_col() == 2);
  for (int i = 1; i <= 5; ++i) t.feed("\r\nline " + std::to_string(i));
  CHECK(t.text(0, 0, 5, 79) == "$\nline 1\nline 2\nline 3\nline 4\nline 5");
  t.feed("\x1b[2;4r");
  t.set_size(8, 80);
  t.feed("\x1b[8;1H\r\nlast");  // the whole screen scrolls again
  CHECK(t.text(7, 0, 7, 79) == "last");
  CHECK(t.text(6, 0, 6, 79) == "line 5");
}

TEST_CASE("terminal: a reset inside of a full-screen program") {
  gui::Terminal t(6, 60);
  t.feed("shell\r\n\x1b[?1049h");
  SUBCASE("a full one leaves it") {
    t.feed("\x1b""c");
    CHECK_FALSE(t.alt_screen());
    CHECK(t.cursor_row() == 0);
  }
  SUBCASE("a soft one does not") {
    t.feed("\x1b[2;5Hvi\x1b[?25l\x1b[!p");
    CHECK(t.alt_screen());
    CHECK(t.cursor_visible());
    CHECK(t.cursor_row() == 1);
    CHECK(t.cursor_col() == 6);
  }
  t.feed(std::string(400, 'x'));
  for (int cols = 59; cols > 1; --cols) t.set_size(6, cols);
  t.set_size(6, 60);
  CHECK(t.text(0, 0, 5, 59).find("xxx") != std::string::npos);
}

TEST_CASE("terminal: the last character once more, so many times") {
  const auto shown = [](const std::string& bytes) {
    gui::Terminal t(4, 10);
    t.feed(bytes);
    return t.text(0, 0, 3, 9);
  };
  CHECK(shown("\x1b[5b") == "\n\n\n");  // none before it
  CHECK(shown("\x1b\x81[b") == "\n\n\n");
  CHECK(shown("a\x1b[5bc") == "aaaaaac\n\n\n");
  CHECK(shown("a\x1b[bc") == "aac\n\n\n");
  CHECK(shown("\xe2\x94\x80\x1b[3b") == "────\n\n\n");
  CHECK(shown("a\x1b[2;2H\xcc\x81\x1b[3b").starts_with("a\n"));  // a mark without a letter has no width
  CHECK(shown("a\x1b[999999999b") == "aaaaaaaaaa\naaaaaaaaaa\naaaaaaaaaa\na");  // one screen of them is enough
  gui::Terminal t(4, 10);
  for (const char c : std::string("\xe2\x94\x80\x1b[3b!")) t.feed(std::string(1, c));
  CHECK(t.text(0, 0, 0, 9) == "────!");
}

TEST_CASE("terminal: a title that does not end, a cursor from a larger screen, control characters as text") {
  gui::Terminal t(20, 29);
  t.feed("\x1b[9;23r\x1b]");  // the sequences of the terminal itself are no part of it
  t.set_size(3, 20);
  t.feed("2;a title\x1b\\x\r\n");
  CHECK(t.title() == "a title");
  t.feed("\x1b]2;" + std::string(100000, 'y') + "\x1b\\z");  // too long to be one
  CHECK(t.title() == "a title");
  CHECK(t.text(0, 0, 1, 19) == "x\nz");
  t.set_size(20, 30);
  t.feed("\x1b[20;30H\x1b[?1049h");
  t.set_size(3, 4);
  t.feed("\x1b[?1049lab\r\n\xc2\x80\xc2\x9b\xc2\xa9");
  CHECK(t.text(2, 0, 2, 3) == "©");
  t.set_size(3, 1);
  t.feed("\xe5\xad\x97\xe5\xad\x97");  // wide ones have no room in one column
  t.set_size(3, 30);
  CHECK(t.cursor_col() < 30);
}

TEST_CASE("terminal: a full-screen program has its own screen and the scrollback stays") {
  gui::Terminal t(3, 10);
  t.feed("shell\r\n");
  t.feed("\x1b[?1049h\x1b[2J\x1b[Hvim");
  CHECK(t.alt_screen());
  CHECK(t.text(0, 0, 0, 9) == "vim");
  t.feed("\x1b[?1049l");
  CHECK_FALSE(t.alt_screen());
  CHECK(t.text(0, 0, 0, 9) == "shell");
}

TEST_CASE("terminal: keys, paste and answers become the bytes a program reads") {
  gui::Terminal t(5, 20);
  t.character(U'a');
  t.character(U'c', {.ctrl = true});
  t.press(gui::TermKey::Up);
  t.press(gui::TermKey::Enter);
  CHECK(t.output() == "a\x03\x1b[A\r");
  t.feed("\x1b[?1h");  // the program asks for the keys of the application (vim, less)
  t.press(gui::TermKey::Up);
  CHECK(t.output() == "\x1bOA");
  t.paste("ls\nwc\r\n");
  CHECK(t.output() == "ls\rwc\r");
  t.feed("\x1b[?2004h");  // bracketed paste
  t.paste("x");
  CHECK(t.output() == "\x1b[200~x\x1b[201~");
  t.feed("\x1b[6n");  // where is the cursor?
  CHECK(t.output() == "\x1b[1;1R");
  t.press(gui::TermKey::F1, {}, 2);
  CHECK(t.output() == "\x1bOQ");
}

TEST_CASE("terminal: wide characters take two cells") {
  gui::Terminal t(2, 10);
  t.feed("\xe4\xb8\xad|");  // 中
  CHECK(t.cell(0, 0).width == 2);
  CHECK(t.cell(0, 1).width == 0);
  CHECK(t.cell(0, 2).ch == U'|');
  CHECK(t.text(0, 0, 0, 9) == "\xe4\xb8\xad|");
}

#ifndef _WIN32
namespace {

// Feeds the terminal from the PTY until `want` is on its screen or a few seconds passed.
bool wait_for(gui::Pty& p, gui::Terminal& t, const std::string& want) {
  for (int i = 0; i < 300; ++i) {
    t.feed(p.read());
    if (auto out = t.output(); !out.empty()) p.write(out);
    if (t.text(0, 0, t.rows() - 1, t.cols() - 1).find(want) != std::string::npos) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

}  // namespace

TEST_CASE("pty: a program runs in the terminal, reads the keys and sees its size") {
  gui::Terminal t(10, 60);
  auto p = gui::Pty::start({.cwd = {}, .argv = {"/bin/sh"}, .env = {"PS1=$ "}, .rows = 10, .cols = 60, .wake = {}});
  REQUIRE(p);
  auto& pty = **p;
  REQUIRE(wait_for(pty, t, "$"));
  pty.write("echo \"[$TERM]\"; stty size\r");
  CHECK(wait_for(pty, t, "[xterm-256color]"));
  CHECK(wait_for(pty, t, "10 60"));
  pty.set_size(12, 70);
  t.set_size(12, 70);
  pty.write("stty size\r");
  CHECK(wait_for(pty, t, "12 70"));
  pty.write("exit 3\r");
  for (int i = 0; i < 300 && !pty.ended(); ++i) {
    (void)pty.read();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(pty.ended());
  CHECK(pty.exit_code() == 3);
}

TEST_CASE("pty: closing the terminal ends the program in it") {
  auto p = gui::Pty::start({.cwd = {}, .argv = {"/bin/sh", "-c", "sleep 30"}, .env = {}, .rows = 5, .cols = 20, .wake = {}});
  REQUIRE(p);
  const auto t0 = std::chrono::steady_clock::now();
  p->reset();
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3));
}
#endif
