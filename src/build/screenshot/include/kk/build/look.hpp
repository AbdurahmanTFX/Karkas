#pragma once
// Does the program start, and is there anything in its window (docs/adr/0123)? A program is started for some seconds on a screen of its own
// that nobody sees (Xvfb, when this computer has it) and its window is looked at; a page is opened as for a screenshot. No model is asked:
// a window of one colour is empty, whatever it was meant to show.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

struct Picture {
  int width = 0, height = 0;
  std::vector<std::uint32_t> pixels;  // 0xRRGGBB, the top row first
};
// The screen as the X server keeps it in a file (xwd, 32 bits a pixel).
Result<Picture> read_xwd(std::string_view bytes);

enum class Seen { Nothing, Empty, Something };
// Nothing: only the ground. Empty: one colour besides it, and it fills a rectangle: a window nobody drew into. Without a ground the whole
// picture is the window.
Seen seen_on(const Picture& p, std::optional<std::uint32_t> ground);

// What looks at one window, one after the other, say together. The later half of them counts: a picture while it loads is not the program.
std::optional<Seen> all_told(const std::vector<Seen>& looks);

struct Look {
  bool started = false, crashed = false, ended = false;  // ended: by itself, before it was looked at to the end
  int exit_code = 0;
  std::optional<Seen> window;  // nothing: it could not be looked at, `why` says it
  std::string why;
  std::string output;  // its last 20 lines
};
// Starts what "build and run" starts, for [done] wait_s seconds, and ends it with all it started. [done] start = false: not at all.
Look look_at(const project::Schema& schema, const project::Config& cfg);
// The exit code of a program the system ended: a wrong address, an abort, a division by zero. Not of one that was asked to end.
bool crashed_with(int exit_code);
// What it wrote ends in an error nobody caught, as Python, Go, Rust, Node, Java and Ruby say it; the exit code of those is an ordinary one.
bool died_of_an_error(std::string_view output);

}  // namespace kk::build
