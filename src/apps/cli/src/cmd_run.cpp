// karkas run [--no-build] [--show] [-- args...] — build the project and run its program (docs/adr/0037).
// For the human (a terminal, the green triangle of karkas-gui): the chat and the agents never run it.
// The build streams to stderr; then the program replaces this process, so its output, exit code and
// signals are its own.
#include <fmt/format.h>
#ifndef _WIN32
#include <unistd.h>
extern char** environ;
#endif

#include <cerrno>
#include <cstring>
#include <iostream>
#include <string_view>

#include "app.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#ifdef _WIN32
#include "kk/base/win_process.hpp"
#endif

namespace kk::cli {

namespace {

void progress(const std::string& m) { std::cerr << "· " << m << "\n" << std::flush; }

// The program's environment: this one without the variables that look like secrets (API keys stay with
// Karkas, as in the agents' builds); everything else — the display, the desktop session — is kept.
// Unless --no-probes is set, KARKAS_PROBE_DIR defaults to <project_root>/.karkas/probes (UX-01).
std::vector<std::string> program_environment(const fs::path& root, bool enable_probes) {
  std::vector<std::string> env;
  bool has_probe_dir = false;
  bool has_probe_run = false;
  for (const auto& kv : base::environment()) {
    auto eq = kv.find('=');
    if (eq == std::string::npos) continue;
    auto name = std::string_view(kv).substr(0, eq);
    if (base::is_secret_name(name)) continue;
    if (name == "KARKAS_PROBE_DIR") has_probe_dir = true;
    if (name == "KARKAS_PROBE_RUN") has_probe_run = true;
    env.push_back(kv);
  }
  if (enable_probes && !has_probe_dir) {
    std::error_code ec;
    auto pdir = root / ".karkas" / "probes";
    fs::create_directories(pdir, ec);
    env.push_back("KARKAS_PROBE_DIR=" + pdir.string());
    if (!has_probe_run) env.push_back(fmt::format("KARKAS_PROBE_RUN=run-{}", base::unix_now()));
  }
  return env;
}

[[noreturn]] void exec_program(const fs::path& root, const build::RunTarget& t, bool enable_probes) {
#ifdef _WIN32
  // No exec on Windows: the program runs as a child on this console, its exit code becomes this one's
  // (docs/adr/0046).
  base::win::SpawnSpec sp;
  sp.argv = t.argv;
  if (t.argv.size() >= 4 && t.argv[1] == "/d" && t.argv[2] == "/s" && t.argv[3] == "/c") {
    sp.command_line = "cmd.exe /d /s /c \"" + (t.argv.size() > 4 ? t.argv[4] : std::string()) + "\"";
  }
  sp.cwd = root;
  sp.env = program_environment(root, enable_probes);
  sp.in = sp.out = sp.err = base::win::SpawnSpec::Io::Inherit;
  std::cout.flush();
  std::cerr.flush();
  auto child = base::win::Child::spawn(sp);
  if (!child) die(fmt::format("cannot start {}: {}", t.shown, child.error().message));
  auto code = child->wait();
  std::exit(code.value_or(1));
#else
  if (::chdir(root.c_str()) != 0) die(fmt::format("cannot enter {}: {}", root.string(), std::strerror(errno)));
  auto env_s = program_environment(root, enable_probes);
  std::vector<char*> env;
  for (auto& e : env_s) env.push_back(e.data());
  env.push_back(nullptr);
  auto argv_s = t.argv;
  std::vector<char*> argv;
  for (auto& a : argv_s) argv.push_back(a.data());
  argv.push_back(nullptr);
  std::cout.flush();
  std::cerr.flush();
  ::execve(argv[0], argv.data(), env.data());
  die(fmt::format("cannot start {}: {}", t.shown, std::strerror(errno)));
#endif
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("run", "build the project and run its program ([project] run_command, or the entry block's program; a page opens in the browser)");
  static bool no_build = false;
  static bool no_probes = false;
  static bool show = false;
  static std::vector<std::string> args;
  cmd->add_flag("--no-build", no_build, "run the program as it was built last");
  cmd->add_flag("--no-probes", no_probes, "do not set KARKAS_PROBE_DIR for the program");
  cmd->add_flag("--show", show, "print what would run and the programs of the build folder, run nothing");
  cmd->add_option("args", args, "arguments of the program (after --)");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto cfg = project::load_config(root);
    if (!cfg) die(cfg.error().str());
    auto schema = project::load_schema(root);
    if (!schema) die(schema.error().str());
    auto target = build::run_target(*schema, *cfg, args);
    if (show) {
      if (target.ok()) {
        std::cout << "program: " << target.shown << "\n";
        if (target.command && !target.generated.empty()) std::cout << "(instead of " << target.generated << ")\n";
      } else {
        std::cout << build::run_target_help(target, build::program_candidates(root, *cfg));
      }
      return;
    }
    // The build comes first even when Karkas does not know the program yet: the programs it makes are
    // what the human chooses from.
    if (!no_build) {
      progress(cfg->build_command.empty() ? "building" : "building: " + cfg->build_command);
      build::TestService svc(root, *cfg);
      auto b = svc.build_program([](std::string_view s) { std::cerr.write(s.data(), static_cast<std::streamsize>(s.size())) << std::flush; },
                                 [] { progress("waiting: another build of this project is running"); });
      if (!b) die(b.error().message);
      if (!b->ok) {
        progress("build failed");
        if (!b->summary.empty()) std::cerr << b->summary << "\n";
        die(b->timed_out ? "build timed out" : "build failed");
      }
      progress(fmt::format("built in {:.1f} s", static_cast<double>(b->duration.count()) / 1000.0));
      // The build may have settled a project in lang auto (ADR 0079): its card and commands are read again.
      if (auto c = project::load_config(root)) *cfg = std::move(*c);
      if (auto s = project::load_schema(root)) *schema = std::move(*s);
      target = build::run_target(*schema, *cfg, args);
    }
    if (!target.ok()) {
      // The one program of the project's own build is its program (ADR 0079).
      auto adopted = build::adopt_sole_program(*schema, *cfg);
      if (!adopted) die(adopted.error().str());
      if (!adopted->empty()) {
        progress(fmt::format("the program: {} (written to karkas.toml as [project] run_command)", *adopted));
        target = build::run_target(*schema, *cfg, args);
      }
    }
    if (!target.ok()) {
      std::cerr << "karkas: " << build::run_target_help(target, build::program_candidates(root, *cfg));
      std::exit(1);
    }
    if (!target.page.empty()) {  // a page: the browser of the desktop shows it, nothing of the project runs (ADR 0090)
      progress("running: " + target.shown);
      if (!base::open_with_desktop(target.page.string())) {
        die(fmt::format("cannot open {} in a browser (is xdg-open installed?); open it yourself: {}", target.shown, target.page.string()));
      }
      std::cout << "opened in the browser: " << target.page.string() << "\n";
      return;
    }
    if (!target.command && !base::is_executable(target.argv[0])) {
      die(fmt::format("there is no program {} (the build made none: is the entry block's main() there?)", target.shown));
    }
    progress("running: " + target.shown);
    exec_program(root, target, !no_probes);
  });
});

}  // namespace
}  // namespace kk::cli
