#include "kk/build/runner.hpp"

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

#include "kk/base/error.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"

namespace kk::build {

namespace {

// The error lines of a build log, each once, with paths relative to `root`.
std::vector<std::string> error_lines(std::string_view log, const fs::path& root) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  // Raw lines: base::split trims, and the indentation is what marks CMake's message lines.
  std::vector<std::string> all;
  for (std::size_t start = 0; start < log.size();) {
    auto end = log.find('\n', start);
    if (end == std::string_view::npos) end = log.size();
    auto raw = log.substr(start, end - start);
    if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
    if (!base::trim(raw).empty()) all.emplace_back(raw);
    start = end + 1;
  }
  for (std::size_t i = 0; i < all.size(); ++i) {
    auto line = all[i];
    auto l = base::to_lower(line);
    bool is_err = base::contains(l, "error:") || base::contains(l, "undefined reference") || base::contains(l, "multiple definition") ||
                  base::contains(l, "ld returned") ||
                  base::contains(l, "fatal error") || base::contains(l, "cmake error") ||
                  base::contains(l, "no such file or directory") || base::contains(l, "killed after") ||
                  base::contains(l, "cannot open output file");  // Windows: the program still runs (docs/adr/0084)
    if (!is_err) continue;
    // CMake puts the message on the indented lines under "CMake Error at <file>:<line> (<command>):";
    // without them the error says where, not what.
    if (base::contains(l, "cmake error")) {
      for (std::size_t k = i + 1, n = 0; k < all.size() && n < 4; ++k, ++n) {
        const auto& next = all[k];
        if (next.empty() || (next.front() != ' ' && next.front() != '\t')) break;
        line += " " + std::string(base::trim(next));
        i = k;
      }
    }
    line = without_root(std::move(line), root);
    line = std::string(base::trim(line));
    if (line.size() > 300) line = line.substr(0, 300) + "...";
    if (seen.insert(line).second) out.push_back(line);
  }
  return out;
}

// What a build that failed says in few lines. Of one that was ended before its end first why, and what it was at.
std::string summary_of(const base::RunResult& r, const fs::path& root, std::string_view otherwise) {
  const auto errors = compress_build_log(r.output, root);
  if (r.cut.empty()) return errors.empty() ? std::string(otherwise) : errors;
  std::string at;
  for (const auto& l : base::split(r.output, '\n')) {
    if (!base::trim(l).empty() && !l.starts_with("[karkas]")) at = base::trim(l);
  }
  auto out = "the build is not finished: " + r.cut;
  if (!at.empty()) out += "\nit last wrote: " + base::truncate_utf8(at, 300);
  return errors.empty() ? out : out + "\n" + errors;
}

}  // namespace

std::string compress_build_log(std::string_view log, const fs::path& root, std::size_t max_lines) {
  auto out = error_lines(log, root);
  if (out.size() > max_lines) {
    const auto extra = out.size() - max_lines;
    out.resize(max_lines);
    out.push_back(fmt::format("... {} more error lines", extra));
  }
  return base::join(out, "\n");
}

std::vector<std::string> build_errors(std::string_view log, const fs::path& root, std::size_t max) {
  auto out = error_lines(log, root);
  if (out.size() > max) out.resize(max);
  return out;
}

std::vector<std::string> failed_outputs(std::string_view log) {
  std::vector<std::string> out;
  constexpr std::string_view kFailed = "FAILED: ";
  for (const auto& raw : base::split(log, '\n')) {
    std::string_view line = base::trim(raw);
    if (!line.starts_with(kFailed)) continue;
    line.remove_prefix(kFailed.size());
    if (line.starts_with("[code=")) line.remove_prefix(std::min(line.size(), line.find(']') + 1));
    for (auto& name : base::split_ws(line)) out.push_back(std::move(name));
  }
  return out;
}

std::string compress_build_warnings(std::string_view log, const fs::path& root, std::size_t max_lines) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  std::size_t extra = 0;
  for (const auto& raw : base::split(log, '\n')) {
    auto line = std::string(base::trim(raw));
    if (!base::contains(base::to_lower(line), ": warning:")) continue;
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
  return base::join(out, "\n");
}

base::RunOptions patient(std::vector<std::string> argv, const fs::path& cwd, const Patience& patience) {
  constexpr std::size_t kFlood = 256u << 20;  // a program that asks an empty input for a command again and again writes that in seconds
  base::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = cwd;
  o.timeout = {};
  o.silence = patience.silence;
  if (patience.silence.count() > 0) o.flood = kFlood;
  o.stop = patience.stop;
  o.stop_time = std::chrono::seconds(3);
  return o;
}

Result<BuildResult> build_command(const std::string& command, const fs::path& cwd, const Patience& patience,
                                      const base::OutputSink& on_output) {
  BuildResult br;
  auto ro = patient(base::shell_argv(command), cwd, patience);
  ro.on_output = on_output;
  ro.env["CMAKE_EXPORT_COMPILE_COMMANDS"] = "ON";  // a build tree CMake makes for it says what it compiles (docs/adr/0121)
  auto r = base::run(ro);
  if (!r) return std::unexpected(r.error());
  br.log = r->output;
  br.ok = r->ok();
  br.timed_out = r->timed_out;
  br.cut = r->cut;
  br.duration = r->duration;
  br.warnings = compress_build_warnings(r->output, cwd);
  if (!br.ok) {
    br.summary = summary_of(*r, cwd, fmt::format("build command failed (exit {}): {}", r->exit_code, command));
    br.errors = build_errors(r->output, cwd);
    br.failed = failed_outputs(r->output);
  }
  return br;
}

Result<BuildResult> build(const BuildOptions& opts) {
  BuildResult br;
  auto bdir = opts.build_dir.empty() ? opts.source / "build" : opts.build_dir;
  auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> conf = {"cmake", "-S", opts.source.string(), "-B", bdir.string(), "-G", "Ninja",
                                   "-DCMAKE_BUILD_TYPE=Debug"};
  if (!opts.doctest_include.empty()) conf.push_back("-DKARKAS_DOCTEST_DIR=" + opts.doctest_include);
  conf.insert(conf.end(), opts.cmake_args.begin(), opts.cmake_args.end());
  auto co = patient(conf, opts.source, opts.patience);
  co.timeout = opts.timeout;
  co.on_output = opts.on_output;
  auto c = base::run(co);
  if (!c) return std::unexpected(c.error());
  br.log = c->output;
  if (!c->ok()) {
    br.timed_out = c->timed_out;
    br.cut = c->cut;
    br.summary = summary_of(*c, opts.source, "cmake configure failed");
    br.errors = build_errors(c->output, opts.source);
    br.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
    return br;
  }
  std::vector<std::string> b = {"cmake", "--build", bdir.string()};
  if (!opts.targets.empty()) {
    b.push_back("--target");
    for (const auto& t : opts.targets) b.push_back(t);
  }
  if (opts.keep_going) b.insert(b.end(), {"--", "-k", "0"});  // ninja: no limit of failures
  auto ro = patient(b, opts.source, opts.patience);
  if (opts.timeout.count() > 0) {
    ro.timeout = std::max(opts.timeout - std::chrono::duration_cast<std::chrono::seconds>(c->duration), std::chrono::seconds(10));
  }
  ro.on_output = opts.on_output;
  auto r = base::run(ro);
  if (!r) return std::unexpected(r.error());
  br.log += r->output;
  br.ok = r->ok();
  br.timed_out = r->timed_out;
  br.cut = r->cut;
  br.warnings = compress_build_warnings(r->output, opts.source);
  if (!br.ok) {
    br.summary = summary_of(*r, opts.source, "build failed");
    br.errors = build_errors(r->output, opts.source);
    br.failed = failed_outputs(r->output);
  }
  br.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
  return br;
}

}  // namespace kk::build
