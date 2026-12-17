# 0077 — A terminal of the project in the bottom panel

Status: accepted (new dependency: libvterm)

## Context

The human asked for the console of the project under the schema, as in VS Code: a real terminal where `vim`, `htop`,
`less` or a REPL work, not a box that shows the output of one command. A real terminal is two parts:

- a pseudo-terminal (PTY) the shell runs in: `posix_openpt` on Linux and macOS, ConPTY (`CreatePseudoConsole`,
  Windows 10 1809 and later) on Windows;
- an emulator of a VT terminal (xterm): the escape sequences of colors (16, 256, 24-bit), the cursor, the scroll
  region, the alternate screen of full-screen programs, the modes of the keys, mouse reports and bracketed paste,
  UTF-8 and wide characters.

The emulator is the large and subtle part; writing one of our own that `vim` and `htop` accept is weeks of work and a
source of bugs. Karkas had no such library.

## Decision

- **libvterm 0.3.3** (MIT, C99, no dependencies; the emulator of Neovim before it took the code in) is the emulator.
  As every dependency (section 18): the system's package first (`pkg-config vterm`: Arch `libvterm`, Debian
  `libvterm-dev`), else the release tarball pinned by its SHA-256 and built
  as a static library of its nine C files (the tarball carries the generated encoding tables: no Perl is needed).
  Only karkas-gui links it.
- The PTY is our own small code (`apps/gui/pty.{hpp,cpp}`, about 300 lines): on POSIX `posix_openpt` + `fork` +
  `setsid` + `TIOCSCTTY`, the environment prepared before `fork` (nothing that allocates runs in the child); on Windows
  ConPTY, its functions looked up at run time, so a Windows older than 1809 gets a message, not a crash.
- One thread per terminal does the I/O of the PTY (reads into a buffer, writes what waits): the GUI thread never waits
  for the shell (the invariant of `apps.gui`). The GUI thread feeds libvterm at most 256 KiB a frame and asks for the
  next frame when more waits, so `cat` of a large file does not freeze the window. Idle, the thread sleeps in `poll`
  (`ReadFile` on Windows) and the window is not redrawn.
- The tab "Terminal" of the bottom panel starts the shell of the user (`$SHELL`, else the one of the user database,
  else `/bin/sh`; Windows: `%COMSPEC%`) in the root of the project, with `TERM=xterm-256color`, when it is first shown,
  not when Karkas starts. While the terminal has the keyboard, the keys are the shell's: only chords with Ctrl+Shift
  stay Karkas's (Ctrl+Shift+C and Ctrl+Shift+V copy and paste).

## Consequences

- One more library for packagers; it is small and in every distribution. The tarball fallback keeps the build
  offline-capable after the first fetch like every other pinned source.
- The ConPTY code is compiled by the Windows builds; it was not run on a real Windows when this was written.
- Not done: several terminals at once, splitting, links in the output, search in the scrollback. The scrollback keeps
  the last 5000 lines.
