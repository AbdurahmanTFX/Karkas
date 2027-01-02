#pragma once
// Subprocesses with timeouts and a cleaned environment (API keys and other secrets are never passed on).
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::base {

namespace fs = std::filesystem;

// Called with each piece of a child's output as it comes (stdout + stderr merged), from the
// calling thread.
using OutputSink = std::function<void(std::string_view)>;

struct RunOptions {
  std::vector<std::string> argv;
  fs::path cwd;
  std::chrono::milliseconds timeout{300'000};  // 0: as long as it needs
  std::map<std::string, std::string> env;  // added on top of the cleaned environment
  bool clean_env = true;
  // With clean_env = false: variables removed from the inherited environment (e.g. an API key
  // that would take precedence over a subscription login).
  std::vector<std::string> unset_env;
  std::size_t max_output = 8u << 20;  // bytes kept (stdout + stderr merged)
  // The output as it comes; it is kept in RunResult as well. "Build and run" streams its build
  // (ADR 0037).
  OutputSink on_output;
  bool no_core = false;  // it may well crash (a change that is tried): the system keeps no picture of it
  // Asked a few times a second on the calling thread while the program runs; yes ends it with all it started (docs/adr/0098). It is asked
  // to end first and has `stop_time` to put its things in order.
  std::function<bool()> stop;
  std::chrono::milliseconds stop_time{10'000};
  // For a program nobody can tell the time of, like tests (docs/adr/0100): it works as long as it says something. One that has written
  // nothing for so long, or more bytes than that, hangs and is ended with all it started; 0: it may.
  std::chrono::milliseconds silence{0};
  std::size_t flood = 0;
  // What it writes to stderr comes in RunResult::errors: for a program whose answer is read, like git, which has a word for its user too
  // in the middle of a command that goes well.
  bool errors_apart = false;
};

struct RunResult {
  int exit_code = -1;
  bool timed_out = false;  // RunOptions::timeout, or it hung
  std::string output;
  std::chrono::milliseconds duration{0};
  bool stopped = false;  // RunOptions::stop said yes
  bool hung = false;     // RunOptions::silence or flood
  std::string cut;       // why it was ended before its own end, in words; "" when it ended by itself
  std::string errors;    // RunOptions::errors_apart
  // Why it failed, in its own words.
  [[nodiscard]] const std::string& complaint() const { return errors.empty() ? output : errors; }
  [[nodiscard]] bool ok() const { return !timed_out && !stopped && exit_code == 0; }
};
Result<RunResult> run(const RunOptions& opts);

// A command line run by the system's shell: {"sh", "-c", command}; Windows: cmd.exe /d /s /c (docs/adr/0046).
std::vector<std::string> shell_argv(const std::string& command);

// `command` as cmd.exe has to read it: the programs it names get backslashes ("build/app --x=a/b && ./run" ->
// "build\app --x=a/b && .\run"), because cmd.exe takes "/app" for a switch of a program "build" (docs/adr/0084).
// shell_argv does it on Windows; karkas.toml keeps one spelling for every system.
std::string cmd_exe_command(std::string command);

// Environment for child processes: a whitelist of the parent's variables, without
// anything that looks like a secret, plus `extra`.
std::map<std::string, std::string> clean_environment(const std::map<std::string, std::string>& extra = {});
bool is_secret_name(std::string_view name);

}  // namespace kk::base
