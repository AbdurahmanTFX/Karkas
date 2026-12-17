#pragma once
// The pseudo-terminal a shell runs in (docs/adr/0077): posix_openpt and fork on Linux and macOS, ConPTY on Windows.
// One thread of its own does the I/O, so nothing here waits for the program: read() takes what came, write() queues.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/error.hpp"

namespace kk::gui {

struct PtyOptions {
  std::filesystem::path cwd;
  std::vector<std::string> argv;  // the program and its arguments; empty: the user's shell
  std::vector<std::string> env;   // NAME=value, over the environment of this process
  int rows = 24;
  int cols = 80;
  std::function<void()> wake;  // from the I/O thread: output came, or the program ended
};

class Pty {
 public:
  static kk::Result<std::unique_ptr<Pty>> start(PtyOptions options);
  ~Pty();  // hangs up the program (and what it started in its terminal) and waits for it a moment
  Pty(const Pty&) = delete;
  Pty& operator=(const Pty&) = delete;

  // What the program wrote since the last call, at most `limit` bytes; the rest stays for the next call.
  std::string read(std::size_t limit = static_cast<std::size_t>(-1));
  [[nodiscard]] bool has_output() const;
  void write(std::string_view bytes);
  void set_size(int rows, int cols);
  // The program ended and everything it wrote was read.
  [[nodiscard]] bool ended() const;
  [[nodiscard]] int exit_code() const;  // -1 while it runs or when it is not known
  [[nodiscard]] const std::string& program() const;

  struct Impl;

 private:
  explicit Pty(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> d_;
};

// The shell of the user: $SHELL, else the one of the user database, else /bin/sh (Windows: %COMSPEC%, else cmd.exe).
std::string default_shell();

}  // namespace kk::gui
