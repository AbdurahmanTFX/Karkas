#include "kk/base/process.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"

#ifdef _WIN32
#include "kk/base/win_process.hpp"
#else
#include <sys/resource.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <reproc++/reproc.hpp>
#include <system_error>
#include <tuple>

#include "family.hpp"
#endif

namespace kk::base {

namespace {

constexpr auto kAskEvery = std::chrono::milliseconds(200);  // RunOptions::stop

// All variables a program gets.
std::map<std::string, std::string> whole_environment(const RunOptions& opts) {
  if (opts.clean_env) return clean_environment(opts.env);
  auto env = opts.env;  // they win over those of this process
  for (const auto& kv : environment()) {
    const auto eq = kv.find('=');
    if (eq == std::string::npos) continue;
    const auto name = kv.substr(0, eq);
    if (std::ranges::find(opts.unset_env, name) == opts.unset_env.end()) env.emplace(name, kv.substr(eq + 1));
  }
  return env;
}

std::string span(std::chrono::milliseconds t) {
  return t.count() % 1000 == 0 ? fmt::format("{} s", t.count() / 1000) : fmt::format("{} ms", t.count());
}

// What a program writes: kept, passed on, and the sign that it still works (RunOptions::silence and flood).
class Listener {
 public:
  Listener(const RunOptions& opts, RunResult& r) : opts_(opts), r_(r) {}

  void take(std::string_view text, bool of_errors = false) {
    if (text.empty()) return;
    auto& kept = of_errors ? r_.errors : r_.output;
    if (kept.size() < opts_.max_output) kept.append(text);
    if (opts_.on_output) opts_.on_output(text);
    written_ += text.size();
    silent_ = {};
  }

  // Nothing came while somebody listened. Time in which nobody did (the laptop slept, Ctrl+Z) is no silence of the program.
  void nothing(std::chrono::steady_clock::duration listened) { silent_ += listened; }

  // How long to listen at most before looking again whether it hangs; none: as long as it takes.
  [[nodiscard]] std::optional<std::chrono::milliseconds> patience() const {
    if (opts_.silence.count() <= 0) return std::nullopt;
    return std::clamp(std::chrono::ceil<std::chrono::milliseconds>(opts_.silence - silent_), std::chrono::milliseconds(1), std::chrono::milliseconds(60'000));
  }

  // The result says why.
  bool hangs() {
    if (opts_.flood > 0 && written_ > opts_.flood) {
      r_.cut = fmt::format("it writes without an end, {} bytes so far", written_);
    } else if (opts_.silence.count() > 0 && silent_ >= opts_.silence) {
      r_.cut = fmt::format("it wrote nothing for {}", span(opts_.silence));
    } else {
      return false;
    }
    r_.hung = r_.timed_out = true;
    return true;
  }

 private:
  const RunOptions& opts_;
  RunResult& r_;
  std::size_t written_ = 0;
  std::chrono::steady_clock::duration silent_{0};
};

#ifdef _WIN32

// Not by reproc: it quotes the command of cmd.exe like the argument of a program, and what a program has started outlives its end
// (docs/adr/0046).
VoidResult run_to_end(const RunOptions& opts, RunResult& r) {
  win::SpawnSpec sp;
  sp.argv = opts.argv;
  sp.cwd = opts.cwd;
  sp.env.emplace();
  for (const auto& [name, value] : whole_environment(opts)) sp.env->push_back(name + "=" + value);
  sp.err = opts.errors_apart ? win::SpawnSpec::Io::Pipe : win::SpawnSpec::Io::ToStdout;
  auto child = win::Child::spawn(sp);
  if (!child) return kk::fail("run", child.error().message);
  constexpr auto kNap = std::chrono::milliseconds(5);
  const auto start = std::chrono::steady_clock::now();
  auto ask_at = start + kAskEvery;
  std::array<char, 4096> piece{};
  Listener listener(opts, r);
  const auto hear = [&]() -> long {  // how much; less than 0: nobody holds its output any more
    const auto of_answer = child->read_out(piece.data(), piece.size());
    if (of_answer > 0) listener.take({piece.data(), static_cast<std::size_t>(of_answer)});
    if (!opts.errors_apart) return of_answer;
    const auto of_errors = child->read_err(piece.data(), piece.size());
    if (of_errors > 0) listener.take({piece.data(), static_cast<std::size_t>(of_errors)}, true);
    return of_answer < 0 && of_errors < 0 ? -1 : std::max(0L, of_answer) + std::max(0L, of_errors);
  };
  for (long n = 0; (n = hear()) >= 0;) {
    if (r.stopped) {
      if (n == 0) break;  // its last words are read
      continue;
    }
    const auto now = std::chrono::steady_clock::now();
    if (opts.timeout.count() > 0 && now - start >= opts.timeout) {
      r.timed_out = true;
      break;
    }
    if (listener.hangs()) break;
    if (opts.stop && now >= ask_at) {
      ask_at = now + kAskEvery;
      if (opts.stop()) {
        r.stopped = true;
        child->kill_tree();
        continue;
      }
    }
    if (n == 0) {
      std::this_thread::sleep_for(kNap);
      listener.nothing(std::min<std::chrono::steady_clock::duration>(std::chrono::steady_clock::now() - now, 10 * kNap));
    }
  }
  // Its output has ended: it is ending too.
  auto status = r.timed_out ? std::nullopt : child->wait(2000);
  if (status) {
    child->detach();  // what it leaves behind goes on
  } else {
    child->kill_tree();
    status = child->wait(2000);
  }
  r.exit_code = status.value_or(-1);
  return {};
}

#else

// The limits a program is started with: a child takes over those of its parent, so they are set here for the moment of the start.
class StartLimits {
 public:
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
};

// What a program writes, until its output ends, its time is over, it hangs or its caller stops. A program that is asked to end may write a
// last word: it is read while the program ends.
void read_output(reproc::process& proc, const RunOptions& opts, RunResult& r) {
  std::array<std::uint8_t, 4096> piece{};
  std::atomic<bool> gone = false;  // it was stopped, and has ended with all it started
  std::jthread ending;
  Listener listener(opts, r);
  for (;;) {
    auto wait = listener.patience();
    if (opts.stop) wait = std::min(wait.value_or(kAskEvery), kAskEvery);
    const auto from = std::chrono::steady_clock::now();
    const auto [events, failed] = proc.poll(reproc::event::out | reproc::event::err, wait ? reproc::milliseconds(*wait) : reproc::infinite);
    if (failed && !(opts.stop && failed == std::errc::interrupted)) return;  // its output has ended; a signal ends the wait of who cannot be asked
    if ((events & reproc::event::deadline) != 0) {
      r.timed_out = true;
      return;
    }
    bool heard = false;
    for (const auto& [stream, event] : {std::pair(reproc::stream::out, +reproc::event::out), std::pair(reproc::stream::err, +reproc::event::err)}) {
      if ((events & event) == 0) continue;
      const auto [n, broken] = proc.read(stream, piece.data(), piece.size());
      listener.take({reinterpret_cast<const char*>(piece.data()), broken ? 0 : n}, stream == reproc::stream::err);
      heard = true;
    }
    if (!heard && gone) return;  // who still holds its output is none of its family
    if (!heard && wait) listener.nothing(std::min<std::chrono::steady_clock::duration>(std::chrono::steady_clock::now() - from, *wait));
    if (!r.stopped && listener.hangs()) return;
    if (opts.stop && !r.stopped && opts.stop()) {
      r.stopped = true;
      ending = std::jthread([&gone, pid = proc.pid().first, time = opts.stop_time] {
        end_family(pid, time);
        gone = true;
      });
    }
  }
}

VoidResult run_to_end(const RunOptions& opts, RunResult& r) {
  std::vector<std::string> argv = opts.argv;
  argv[0] = find_in_path(argv[0]);
  reproc::process proc;
  reproc::options o;
  o.env.behavior = reproc::env::empty;
  o.env.extra = reproc::env(whole_environment(opts));
  std::string cwd = opts.cwd.string();
  if (!cwd.empty()) o.working_directory = cwd.c_str();
  o.redirect.err.type = opts.errors_apart ? reproc::redirect::pipe : reproc::redirect::stdout_;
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
  read_output(proc, opts, r);
  if (r.timed_out) end_family(proc.pid().first);  // a test runner starts another one, a build its compilers
  // Its output has ended: it is ending too; its own exit code.
  int status = -1;
  std::error_code wec = std::make_error_code(std::errc::timed_out);
  if (!r.timed_out) std::tie(status, wec) = proc.wait(reproc::milliseconds(2000));
  if (wec) std::tie(status, wec) = proc.stop(o.stop);
  r.exit_code = status;
  return {};
}

#endif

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
                                             // where the blocks from the internet lie, for a Karkas started by a Karkas (ADR 0105)
                                             "KARKAS_LIBRARY",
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
  const auto t0 = std::chrono::steady_clock::now();
  RunResult r;
  if (auto ended = run_to_end(opts, r); !ended) return std::unexpected(ended.error());
  r.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
  if (r.hung) {
    r.output += fmt::format("\n[karkas] ended: {}\n", r.cut);
  } else if (r.timed_out) {
    r.cut = "it took longer than " + span(opts.timeout);
    r.output += fmt::format("\n[karkas] killed after {} ms timeout\n", opts.timeout.count());
  } else if (r.stopped) {
    r.cut = "it was stopped";
  }
  if (r.timed_out) r.exit_code = -1;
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
