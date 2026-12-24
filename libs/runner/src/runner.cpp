#include "kk/runner/runner.hpp"

#include <fmt/format.h>

#ifdef __linux__
#include <sys/resource.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <thread>
#include <tuple>

#include "kk/core/platform.hpp"
#include "kk/core/text.hpp"

#ifdef _WIN32
#include "kk/core/win_process.hpp"
#else
#include <reproc++/drain.hpp>
#include <reproc++/reproc.hpp>

#include "family.hpp"
#endif

namespace kk::runner {

bool is_secret_name(std::string_view name) {
  auto n = core::to_lower(name);
  for (const char* s : {"key", "token", "secret", "password", "passwd", "credential", "auth", "cookie"}) {
    if (core::contains(n, s)) return true;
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
  for (const auto& kv : core::environment()) {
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

namespace {

// All variables a program gets.
std::map<std::string, std::string> whole_environment(const RunOptions& opts) {
  if (opts.clean_env) return clean_environment(opts.env);
  auto env = opts.env;  // they win over those of this process
  for (const auto& kv : core::environment()) {
    const auto eq = kv.find('=');
    if (eq == std::string::npos) continue;
    const auto name = kv.substr(0, eq);
    if (std::ranges::find(opts.unset_env, name) == opts.unset_env.end()) env.emplace(name, kv.substr(eq + 1));
  }
  return env;
}

void take(const RunOptions& opts, RunResult& r, std::string_view text) {
  if (r.output.size() < opts.max_output) r.output.append(text);
  if (opts.on_output && !text.empty()) opts.on_output(text);
}

#ifdef _WIN32

// Not by reproc: it quotes the command of cmd.exe like the argument of a program, and what a program has started outlives its end
// (docs/adr/0046).
kk::VoidResult run_to_end(const RunOptions& opts, RunResult& r) {
  core::win::SpawnSpec sp;
  sp.argv = opts.argv;
  sp.cwd = opts.cwd;
  sp.env.emplace();
  for (const auto& [name, value] : whole_environment(opts)) sp.env->push_back(name + "=" + value);
  sp.err = core::win::SpawnSpec::Io::ToStdout;
  auto child = core::win::Child::spawn(sp);
  if (!child) return kk::fail("run", child.error().message);
  const auto start = std::chrono::steady_clock::now();
  std::array<char, 4096> piece{};
  for (long n = 0; (n = child->read_out(piece.data(), piece.size())) >= 0;) {  // until nobody holds its output any more
    take(opts, r, {piece.data(), static_cast<std::size_t>(n)});
    if (opts.timeout.count() > 0 && std::chrono::steady_clock::now() - start >= opts.timeout) {
      r.timed_out = true;
      break;
    }
    if (n == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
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

// reproc closes in the child every file number up to the limit of open files, one by one: 0.1 to 0.3 s for each program where that is
// 524288, and above a million it starts none at all. A child takes over the limit of its parent, so it is low while one is started.
class LowFileLimit {
 public:
#ifdef __linux__
  LowFileLimit() : hold_(one_at_a_time()) {  // two of them would put back what the other one has set
    if (::getrlimit(RLIMIT_NOFILE, &usual_) != 0 || usual_.rlim_cur <= kLow) return;
    auto low = usual_;
    low.rlim_cur = kLow;
    set_ = ::setrlimit(RLIMIT_NOFILE, &low) == 0;
  }
  ~LowFileLimit() {
    if (set_) ::setrlimit(RLIMIT_NOFILE, &usual_);
  }
  LowFileLimit(const LowFileLimit&) = delete;
  LowFileLimit& operator=(const LowFileLimit&) = delete;
  // It runs: how many files it may open is its own matter again.
  void started(int pid) const {
    if (set_ && pid > 0) ::prlimit(pid, RLIMIT_NOFILE, &usual_, nullptr);
  }

 private:
  static constexpr rlim_t kLow = 4096;
  static std::mutex& one_at_a_time() {
    static std::mutex m;
    return m;
  }
  std::unique_lock<std::mutex> hold_;
  rlimit usual_{};
  bool set_ = false;
#else
  void started(int) const {}
#endif
};

kk::VoidResult run_to_end(const RunOptions& opts, RunResult& r) {
  std::vector<std::string> argv = opts.argv;
  argv[0] = core::find_in_path(argv[0]);
  reproc::process proc;
  reproc::options o;
  o.env.behavior = reproc::env::empty;
  o.env.extra = reproc::env(whole_environment(opts));
  std::string cwd = opts.cwd.string();
  if (!cwd.empty()) o.working_directory = cwd.c_str();
  o.redirect.err.type = reproc::redirect::stdout_;
  o.redirect.in.type = reproc::redirect::discard;
  o.deadline = reproc::milliseconds(opts.timeout.count());
  o.stop = {{reproc::stop::terminate, reproc::milliseconds(2000)}, {reproc::stop::kill, reproc::milliseconds(2000)}, {}};
  std::error_code ec;
  {
    const LowFileLimit limit;
    ec = proc.start(argv, o);
    if (!ec) limit.started(proc.pid().first);
  }
  if (ec) return kk::fail("run", fmt::format("cannot start {}: {}", opts.argv[0], ec.message()));
  auto sink = [&](reproc::stream, const uint8_t* buf, size_t n) -> std::error_code {
    take(opts, r, {reinterpret_cast<const char*>(buf), n});
    return {};
  };
  ec = reproc::drain(proc, sink, reproc::sink::null);
  if (ec == std::errc::timed_out) r.timed_out = true;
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

// A line of a tool's output with the paths under `root` made relative to it. Compilers and CMake write C:/p/a.cpp on
// Windows too, other programs C:\p\a.cpp (docs/adr/0084).
std::string without_root(std::string line, const fs::path& root) {
  if (root.empty()) return line;
  line = core::replace_all(std::move(line), root.generic_string() + "/", "");
#ifdef _WIN32
  line = core::replace_all(std::move(line), fs::path(root).make_preferred().string() + "\\", "");
#endif
  return line;
}

}  // namespace

kk::Result<RunResult> run(const RunOptions& opts) {
  if (opts.argv.empty()) return kk::fail("run", "empty command");
  const auto t0 = std::chrono::steady_clock::now();
  RunResult r;
  if (auto ended = run_to_end(opts, r); !ended) return std::unexpected(ended.error());
  r.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
  if (r.timed_out) {
    r.exit_code = -1;
    r.output += fmt::format("\n[karkas] killed after {} ms timeout\n", opts.timeout.count());
  }
  return r;
}

namespace {

// The error lines of a build log, each once, with paths relative to `root`.
std::vector<std::string> error_lines(std::string_view log, const fs::path& root) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  // Raw lines: core::split trims, and the indentation is what marks CMake's message lines.
  std::vector<std::string> all;
  for (std::size_t start = 0; start < log.size();) {
    auto end = log.find('\n', start);
    if (end == std::string_view::npos) end = log.size();
    auto raw = log.substr(start, end - start);
    if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
    if (!core::trim(raw).empty()) all.emplace_back(raw);
    start = end + 1;
  }
  for (std::size_t i = 0; i < all.size(); ++i) {
    auto line = all[i];
    auto l = core::to_lower(line);
    bool is_err = core::contains(l, "error:") || core::contains(l, "undefined reference") || core::contains(l, "ld returned") ||
                  core::contains(l, "fatal error") || core::contains(l, "cmake error") ||
                  core::contains(l, "no such file or directory") || core::contains(l, "killed after") ||
                  core::contains(l, "cannot open output file");  // Windows: the program still runs (docs/adr/0084)
    if (!is_err) continue;
    // CMake puts the message on the indented lines under "CMake Error at <file>:<line> (<command>):";
    // without them the error says where, not what.
    if (core::contains(l, "cmake error")) {
      for (std::size_t k = i + 1, n = 0; k < all.size() && n < 4; ++k, ++n) {
        const auto& next = all[k];
        if (next.empty() || (next.front() != ' ' && next.front() != '\t')) break;
        line += " " + std::string(core::trim(next));
        i = k;
      }
    }
    line = without_root(std::move(line), root);
    line = std::string(core::trim(line));
    if (line.size() > 300) line = line.substr(0, 300) + "...";
    if (seen.insert(line).second) out.push_back(line);
  }
  return out;
}

}  // namespace

std::string compress_build_log(std::string_view log, const fs::path& root, std::size_t max_lines) {
  auto out = error_lines(log, root);
  if (out.size() > max_lines) {
    const auto extra = out.size() - max_lines;
    out.resize(max_lines);
    out.push_back(fmt::format("... {} more error lines", extra));
  }
  return core::join(out, "\n");
}

std::vector<std::string> build_errors(std::string_view log, const fs::path& root, std::size_t max) {
  auto out = error_lines(log, root);
  if (out.size() > max) out.resize(max);
  return out;
}

std::vector<std::string> failed_outputs(std::string_view log) {
  std::vector<std::string> out;
  constexpr std::string_view kFailed = "FAILED: ";
  for (const auto& raw : core::split(log, '\n')) {
    std::string_view line = core::trim(raw);
    if (!line.starts_with(kFailed)) continue;
    line.remove_prefix(kFailed.size());
    if (line.starts_with("[code=")) line.remove_prefix(std::min(line.size(), line.find(']') + 1));
    for (auto& name : core::split_ws(line)) out.push_back(std::move(name));
  }
  return out;
}

std::string compress_build_warnings(std::string_view log, const fs::path& root, std::size_t max_lines) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  std::size_t extra = 0;
  for (const auto& raw : core::split(log, '\n')) {
    auto line = std::string(core::trim(raw));
    if (!core::contains(core::to_lower(line), ": warning:")) continue;
    line = without_root(std::move(line), root);
    if (line.size() > 300) line = line.substr(0, 300) + "...";
    if (!seen.insert(line).second) continue;
    if (out.size() < max_lines) {
      out.push_back(line);
    } else {
      ++extra;
    }
  }
  if (extra > 0) out.push_back(fmt::format("... {} more warning lines", extra));
  return core::join(out, "\n");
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

kk::Result<BuildResult> build_command(const std::string& command, const fs::path& cwd, std::chrono::seconds timeout,
                                      const OutputSink& on_output) {
  BuildResult br;
  RunOptions ro{shell_argv(command), cwd, timeout};
  ro.on_output = on_output;
  auto r = run(ro);
  if (!r) return std::unexpected(r.error());
  br.log = r->output;
  br.ok = r->ok();
  br.timed_out = r->timed_out;
  br.duration = r->duration;
  br.warnings = compress_build_warnings(r->output, cwd);
  if (!br.ok) {
    br.summary = compress_build_log(r->output, cwd);
    if (br.summary.empty()) {
      br.summary = r->timed_out ? fmt::format("build command timed out after {} s: {}", timeout.count(), command)
                                : fmt::format("build command failed (exit {}): {}", r->exit_code, command);
    }
  }
  return br;
}

kk::Result<BuildResult> build(const BuildOptions& opts) {
  BuildResult br;
  auto bdir = opts.build_dir.empty() ? opts.source / "build" : opts.build_dir;
  auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> conf = {"cmake", "-S", opts.source.string(), "-B", bdir.string(), "-G", "Ninja",
                                   "-DCMAKE_BUILD_TYPE=Debug"};
  if (!opts.doctest_include.empty()) conf.push_back("-DKARKAS_DOCTEST_DIR=" + opts.doctest_include);
  conf.insert(conf.end(), opts.cmake_args.begin(), opts.cmake_args.end());
  RunOptions co{conf, opts.source, opts.timeout};
  co.on_output = opts.on_output;
  auto c = run(co);
  if (!c) return std::unexpected(c.error());
  br.log = c->output;
  if (!c->ok()) {
    br.timed_out = c->timed_out;
    br.summary = compress_build_log(c->output, opts.source);
    br.errors = build_errors(c->output, opts.source);
    if (br.summary.empty()) br.summary = "cmake configure failed";
    br.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
    return br;
  }
  std::vector<std::string> b = {"cmake", "--build", bdir.string()};
  if (!opts.targets.empty()) {
    b.push_back("--target");
    for (const auto& t : opts.targets) b.push_back(t);
  }
  if (opts.keep_going) b.insert(b.end(), {"--", "-k", "0"});  // ninja: no limit of failures
  auto remaining = opts.timeout - std::chrono::duration_cast<std::chrono::seconds>(c->duration);
  if (remaining.count() < 10) remaining = std::chrono::seconds(10);
  RunOptions ro{b, opts.source, remaining};
  ro.on_output = opts.on_output;
  auto r = run(ro);
  if (!r) return std::unexpected(r.error());
  br.log += r->output;
  br.ok = r->ok();
  br.timed_out = r->timed_out;
  br.warnings = compress_build_warnings(r->output, opts.source);
  br.summary = br.ok ? "" : compress_build_log(r->output, opts.source);
  if (!br.ok) {
    br.errors = build_errors(r->output, opts.source);
    br.failed = failed_outputs(r->output);
    if (br.summary.empty()) br.summary = r->timed_out ? fmt::format("the build timed out after {} s", opts.timeout.count()) : "build failed";
  }
  br.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
  return br;
}

std::vector<BlockTests> parse_ctest_output(std::string_view out, const fs::path& root) {
  // ctest -V prints "Start N: name" and prefixes every line of test N with "N: ".
  std::map<int, std::string> names;
  std::map<int, std::vector<std::string>> lines;
  std::map<int, bool> passed;
  static const std::regex start_re(R"(^\s*Start\s+(\d+):\s+(\S+))");
  static const std::regex result_re(R"(Test\s+#(\d+):\s+(\S+)\s+\.*\s*(\*{0,3})(Passed|Failed|Not Run|Timeout|Exception|\S+))");
  static const std::regex summary_re(R"(\[doctest\] test cases:\s*(\d+)\s*\|\s*(\d+) passed\s*\|\s*(\d+) failed)");
  for (const auto& l : core::split(out, '\n', false)) {
    // What the tests print first, without a regular expression: a check that fails in a loop fills megabytes.
    const auto digits = std::min(l.find_first_not_of("0123456789"), l.size());
    if (digits > 0 && digits < 9 && l.compare(digits, 2, ": ") == 0) {
      lines[std::stoi(l.substr(0, digits))].push_back(l.substr(digits + 2));
      continue;
    }
    std::smatch m;
    if (std::regex_search(l, m, start_re)) {
      names[std::stoi(m[1])] = m[2];
    } else if (std::regex_search(l, m, result_re)) {
      int n = std::stoi(m[1]);
      names.emplace(n, m[2]);
      passed[n] = m[4] == "Passed";
    }
  }
  std::map<std::string, BlockTests> blocks;
  for (const auto& [n, name] : names) {
    auto slash = name.rfind('/');
    std::string block = slash == std::string::npos ? name : name.substr(0, slash);
    std::string kind = slash == std::string::npos ? "unit" : name.substr(slash + 1);
    if (auto colon = kind.find(':'); colon != std::string::npos) kind.resize(colon);  // "unit:<program>", a standalone test
    auto& bt = blocks[block];
    bt.block = block;
    Counts* c = kind == "contract" ? &bt.contract : kind == "integration" ? &bt.integration : &bt.unit;
    bool found = false;
    std::string current_case;
    std::string pending_loc;
    for (const auto& l : lines[n]) {
      std::smatch m;
      if (l.starts_with("[doctest]") && std::regex_search(l, m, summary_re)) {
        int total = std::stoi(m[1]);
        int pass = std::stoi(m[2]);
        c->total += total;
        c->pass += pass;
        found = true;
      } else if (l.starts_with("TEST CASE:")) {
        current_case = std::string(core::trim(std::string_view(l).substr(10)));
      } else if (core::contains(l, ": ERROR: ") || core::contains(l, ": FATAL ERROR: ")) {
        auto loc = l.substr(0, std::min(l.find(": ERROR: "), l.find(": FATAL ERROR: ")));
        loc = without_root(std::move(loc), root);
        std::string entry = fmt::format("{}: {} ({})", kind, current_case.empty() ? "?" : current_case, loc);
        if (std::find(bt.failures.begin(), bt.failures.end(), entry) == bt.failures.end()) bt.failures.push_back(entry);
      }
    }
    bool ok = passed.contains(n) && passed[n];
    if (!found) {
      // Crash, missing executable or a non-doctest test: count it as one case.
      c->total += 1;
      c->pass += ok ? 1 : 0;
      bool missing = false;
      for (const auto& l : lines[n]) missing = missing || core::contains(l, "Could not find executable");
      if (missing) bt.build_failed = true;
      if (!ok) bt.failures.push_back(fmt::format("{}: {} (no doctest summary: crash or missing executable)", kind, name));
    }
  }
  std::vector<BlockTests> v;
  for (auto& [_, b] : blocks) v.push_back(std::move(b));
  return v;
}

std::string summarize(const std::vector<BlockTests>& blocks) {
  std::string out;
  for (const auto& b : blocks) {
    std::string line = "tests " + b.block;
    if (b.contract.total > 0) line += fmt::format(" contract {}/{}", b.contract.pass, b.contract.total);
    if (b.unit.total > 0) line += fmt::format(" unit {}/{}", b.unit.pass, b.unit.total);
    if (b.integration.total > 0) line += fmt::format(" integration {}/{}", b.integration.pass, b.integration.total);
    if (b.build_failed) line += " build=failed";
    out += line + "\n";
    std::size_t shown = 0;
    for (const auto& f : b.failures) {
      if (++shown > 10) {
        out += fmt::format("fail ... {} more\n", b.failures.size() - 10);
        break;
      }
      out += "fail " + f + "\n";
    }
  }
  return out.empty() ? "tests none\n" : out;
}

kk::Result<TestSummary> test(const TestOptions& opts) {
  TestSummary s;
  auto bdir = opts.build_dir.empty() ? opts.source / "build" : opts.build_dir;
  std::vector<std::string> argv = {"ctest", "--test-dir", bdir.string(), "-V", "--timeout", std::to_string(opts.timeout.count())};
  if (!opts.blocks.empty()) {
    std::vector<std::string> alts;
    for (const auto& b : opts.blocks) alts.push_back(core::replace_all(b, ".", "\\."));
    argv.push_back("-L");
    argv.push_back("^(" + core::join(alts, "|") + ")$");
  }
  std::map<std::string, std::string> env;
  if (!opts.probe_dir.empty()) {
    std::error_code ec;
    fs::create_directories(opts.probe_dir, ec);
    env["KARKAS_PROBE_DIR"] = opts.probe_dir.string();
    if (!opts.probe_run.empty()) env["KARKAS_PROBE_RUN"] = opts.probe_run;
  }
  auto total_timeout = std::chrono::milliseconds(opts.timeout) * 10;
  auto r = run({argv, opts.source, total_timeout, env});
  if (!r) return std::unexpected(r.error());
  s.log = r->output;
  s.blocks = parse_ctest_output(r->output, opts.source);
  s.ok = r->ok() && std::all_of(s.blocks.begin(), s.blocks.end(), [](const BlockTests& b) {
    return !b.build_failed && b.contract.pass == b.contract.total && b.unit.pass == b.unit.total &&
           b.integration.pass == b.integration.total;
  });
  s.text = summarize(s.blocks);
  if (core::contains(r->output, "No tests were found")) s.text = "tests none found\n";
  return s;
}

}  // namespace kk::runner
