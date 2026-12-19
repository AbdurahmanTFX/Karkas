#include "kk/runner/runner.hpp"

#include "log_lines.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/core/text.hpp"
#include "kk/runner/process.hpp"

namespace kk::runner {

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

}  // namespace kk::runner
