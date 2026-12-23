#include "kk/base/process.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <fmt/format.h>
#include <map>
#include <mutex>
#include <reproc++/reproc.hpp>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "family.hpp"
#include "kk/base/error.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"

#ifndef _WIN32
#include <sys/resource.h>
#endif

namespace kk::base {

namespace {

std::string find_program(const std::string& name) { return find_in_path(name); }

// The limits a program is started with: a child takes over those of its parent, so they are set here for the moment of the start.
class StartLimits {
 public:
#ifndef _WIN32
  explicit StartLimits(bool no_core) : hold_(one_at_a_time()) {  // two of them would put back what the other one has set
    // One byte and not none: only then Linux does not even call the program that collects cores.
    if (no_core) core_.put(1);
#ifdef __linux__
    // reproc closes in the child every number up to this limit, one by one: 0.1 to 0.3 s for each program where it is 524288, and above a
    // million it starts none at all (T-0010).
    files_.put(4096, true);
#endif
  }
  // It runs: how many files it may open is its own matter again.
  void started([[maybe_unused]] int pid) const {
#ifdef __linux__
    if (files_.set && pid > 0) ::prlimit(pid, RLIMIT_NOFILE, &files_.usual, nullptr);
#endif
  }

 private:
  struct Limit {
    explicit Limit(decltype(RLIMIT_CORE) which) : what(which) {}
    ~Limit() {
      if (set) ::setrlimit(what, &usual);
    }
    Limit(const Limit&) = delete;
    Limit& operator=(const Limit&) = delete;
    void put(rlim_t to, bool only_down = false) {
      if (::getrlimit(what, &usual) != 0 || usual.rlim_max < to || (only_down && usual.rlim_cur <= to)) return;
      auto now = usual;
      now.rlim_cur = to;
      set = ::setrlimit(what, &now) == 0;
    }
    decltype(RLIMIT_CORE) what;
    rlimit usual{};
    bool set = false;
  };
  static std::mutex& one_at_a_time() {
    static std::mutex m;
    return m;
  }
  std::unique_lock<std::mutex> hold_;
  Limit core_{RLIMIT_CORE};
  Limit files_{RLIMIT_NOFILE};
#else
  explicit StartLimits(bool) {}
  void started(int) const {}
#endif
};

// What a program writes, until its output ends, its time is over or its caller stops. A program that is asked to end may write a last
// word: it is read while the program ends.
void read_output(reproc::process& proc, const RunOptions& opts, RunResult& r) {
  std::array<std::uint8_t, 4096> piece{};
  std::atomic<bool> gone = false;  // it was stopped, and has ended with all it started
  std::jthread ending;
  for (;;) {
    const auto [events, failed] = proc.poll(reproc::event::out, opts.stop ? reproc::milliseconds(200) : reproc::infinite);
    if (failed && !(opts.stop && failed == std::errc::interrupted)) return;  // its output has ended; a signal ends the wait of who cannot be asked
    if ((events & reproc::event::deadline) != 0) {
      r.timed_out = true;
      return;
    }
    if ((events & reproc::event::out) != 0) {
      const auto [n, broken] = proc.read(reproc::stream::out, piece.data(), piece.size());
      const std::string_view text(reinterpret_cast<const char*>(piece.data()), broken ? 0 : n);
      if (r.output.size() < opts.max_output) r.output.append(text);
      if (opts.on_output && !text.empty()) opts.on_output(text);
    } else if (gone) {
      return;  // who still holds its output is none of its family
    }
    if (opts.stop && !r.stopped && opts.stop()) {
      r.stopped = true;
      ending = std::jthread([&gone, pid = proc.pid().first, time = opts.stop_time] {
        end_family(pid, time);
        gone = true;
      });
    }
  }
}

}  // namespace

bool is_secret_name(std::string_view name) {
  auto n = to_lower(name);
  for (const char* s : {"key", "token", "secret", "password", "passwd", "credential", "auth", "cookie"}) {
    if (contains(n, s)) return true;
  }
  return false;
}

std::map<std::string, std::string> clean_environment(const std::map<std::string, std::string>& extra) {
  static const std::set<std::string> keep = {"PATH", "HOME", "USER", "LOGNAME", "LANG", "LC_ALL", "LC_CTYPE",
                                             "TERM", "TMPDIR", "SHELL", "CC", "CXX", "CFLAGS", "CXXFLAGS", "LDFLAGS",
                                             "CCACHE_DIR", "XDG_CACHE_HOME", "PKG_CONFIG_PATH", "CMAKE_PREFIX_PATH",
                                             "CMAKE_GENERATOR", "NINJA_STATUS", "SOURCE_DATE_EPOCH",
                                             // a compiler cache for the builds of agents and tests (ADR 0029)
                                             "CMAKE_C_COMPILER_LAUNCHER", "CMAKE_CXX_COMPILER_LAUNCHER", "CCACHE_BASEDIR",
                                             "CCACHE_NOHASHDIR", "CCACHE_SLOPPINESS", "CCACHE_DISABLE",
#ifdef _WIN32
                                             // what programs on Windows need to start at all (docs/adr/0046)
                                             "SYSTEMROOT", "SYSTEMDRIVE", "WINDIR", "COMSPEC", "PATHEXT", "TEMP", "TMP",
                                             "USERPROFILE", "USERNAME", "HOMEDRIVE", "HOMEPATH", "APPDATA", "LOCALAPPDATA",
                                             "PROGRAMDATA", "PROGRAMFILES", "PROGRAMFILES(X86)", "PROGRAMW6432",
                                             "COMMONPROGRAMFILES", "NUMBER_OF_PROCESSORS", "PROCESSOR_ARCHITECTURE", "OS",
#endif
                                             };
  std::map<std::string, std::string> env;
  for (const auto& kv : environment()) {
    auto eq = kv.find('=');
    if (eq == std::string::npos) continue;
    std::string k = kv.substr(0, eq);
#ifdef _WIN32
    std::string name = k;  // names on Windows have no case ("Path")
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
#else
    const std::string& name = k;
#endif
    if (keep.contains(name) && !is_secret_name(k)) env[k] = kv.substr(eq + 1);
  }
  for (const auto& [k, v] : extra) {
    if (!is_secret_name(k)) env[k] = v;
  }
  return env;
}

Result<RunResult> run(const RunOptions& opts) {
  if (opts.argv.empty()) return kk::fail("run", "empty command");
  auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> argv = opts.argv;
  argv[0] = find_program(argv[0]);
  reproc::process proc;
  reproc::options o;
  std::vector<std::pair<std::string, std::string>> env;
  if (opts.clean_env) {
    o.env.behavior = reproc::env::empty;
    for (const auto& [k, v] : clean_environment(opts.env)) env.emplace_back(k, v);
  } else if (!opts.unset_env.empty()) {
    // The inherited environment without the named variables.
    o.env.behavior = reproc::env::empty;
    std::set<std::string> drop(opts.unset_env.begin(), opts.unset_env.end());
    for (const auto& kv : environment()) {
      auto eq = kv.find('=');
      if (eq == std::string::npos) continue;
      std::string k = kv.substr(0, eq);
      if (!drop.contains(k) && !opts.env.contains(k)) env.emplace_back(k, kv.substr(eq + 1));
    }
    for (const auto& [k, v] : opts.env) env.emplace_back(k, v);
  } else {
    o.env.behavior = reproc::env::extend;
    for (const auto& [k, v] : opts.env) env.emplace_back(k, v);
  }
  o.env.extra = reproc::env(env);
  std::string cwd = opts.cwd.string();
  if (!cwd.empty()) o.working_directory = cwd.c_str();
  o.redirect.err.type = reproc::redirect::stdout_;
  o.redirect.in.type = reproc::redirect::discard;
  o.deadline = reproc::milliseconds(opts.timeout.count());
  o.stop = {{reproc::stop::terminate, reproc::milliseconds(2000)}, {reproc::stop::kill, reproc::milliseconds(2000)}, {}};
  std::error_code ec;
  {
    const StartLimits limits(opts.no_core);
    ec = proc.start(argv, o);
    if (!ec) limits.started(proc.pid().first);
  }
  if (ec) return kk::fail("run", fmt::format("cannot start {}: {}", opts.argv[0], ec.message()));
  RunResult r;
  read_output(proc, opts, r);
  if (r.timed_out) end_family(proc.pid().first);  // a test runner starts another one, a build its compilers
  // Its output has ended: it is ending too; its own exit code. (A terminate sent to a process that has already
  // exited reports no exit code on Windows, docs/adr/0046.)
  int status = -1;
  std::error_code wec = std::make_error_code(std::errc::timed_out);
  if (!r.timed_out) std::tie(status, wec) = proc.wait(reproc::milliseconds(2000));
  if (wec) std::tie(status, wec) = proc.stop(o.stop);
  r.exit_code = r.timed_out ? -1 : status;
  r.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
  if (r.timed_out) r.output += fmt::format("\n[karkas] killed after {} ms timeout\n", opts.timeout.count());
  return r;
}

std::string cmd_exe_command(std::string command) {
  bool start = true;     // the next word names a program
  bool program = false;  // in that word
  bool quoted = false;   // cmd.exe takes a quoted path with either slash
  for (char& c : command) {
    if (c == '"') {
      quoted = !quoted;
      start = false;
    } else if (quoted) {
      continue;
    } else if (c == '&' || c == '|' || c == '(') {
      start = true;
      program = false;
    } else if (c == ' ' || c == '\t') {
      program = false;
    } else {
      if (start) program = c != '/';
      start = false;
      if (program && c == '/') c = '\\';
    }
  }
  return command;
}

std::vector<std::string> shell_argv(const std::string& command) {
#ifdef _WIN32
  return {"cmd.exe", "/d", "/s", "/c", cmd_exe_command(command)};
#else
  return {"sh", "-c", command};
#endif
}

}  // namespace kk::base
