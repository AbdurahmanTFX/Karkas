// karkas done (docs/adr/0123): is the work done? Karkas looks for itself, no model is asked.
#include <fmt/format.h>

#include <cstdlib>
#include <iostream>

#include "app.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/build/hold.hpp"
#include "kk/project/config.hpp"
#include "kk/project/now.hpp"
#include "kk/project/project_files.hpp"

namespace kk::cli {

// Also behind kk_done: checks, keeps the answer and, when it is done, writes `summary` where the next chat reads it.
Result<build::Done> check_and_keep(const fs::path& root, const std::string& since, const std::string& summary) {
  const auto cfg = project::load_config(root);
  if (!cfg) return std::unexpected(cfg.error());
  auto d = build::check_done(root, *cfg, since);
  if (!d) return d;
  if (auto kept = build::save_done(root, *d); !kept) return std::unexpected(kept.error());
  if (d->ok() && !summary.empty()) {
    project::NowNotes add;
    add.done.push_back(summary);
    if (auto noted = project::note_now(root, add); !noted) return std::unexpected(noted.error());
  }
  return d;
}

// kk_done. A question is only noted: the hook at the end of a turn lets the AI stop with it.
Result<std::string> done_text(const fs::path& root, const std::string& summary, const std::string& ask) {
  if (!base::trim(ask).empty()) {
    auto d = build::last_done(root).value_or(build::Done{});
    d.ask = base::trim(ask);
    d.at = base::unix_now();
    if (auto kept = build::save_done(root, d); !kept) return std::unexpected(kept.error());
    return "noted: ask the user now\n";
  }
  const auto d = check_and_keep(root, {}, std::string(base::trim(summary)));
  if (!d) return std::unexpected(d.error());
  return build::to_text(*d) + (d->ok() ? "tell the user what was done; this chat may be cleared then (/clear), a new one gets the state from kk_now\n" : "");
}

namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("done", "is the work done? The cards against the code, the build, the tests, whether the program starts and shows something; what was wrong before the "
                                         "task holds nobody. Exit code 1: not done");
  static std::string since;
  static bool as_json = false, hook = false;
  cmd->add_option("--since", since, "the snapshot the work began with (karkas undo --list); without it the newest one");
  cmd->add_flag("--json", as_json, "the answer for a program");
  cmd->add_flag("--hook", hook, "the hook of Claude Code at the end of a turn (karkas ai connect claude): keeps it at work until what it changed was checked");
  cmd->callback([&app] {
    if (hook) {
      if (app.project_opt.empty() && !project::find_project_root(fs::current_path())) return;
      if (const auto cfg = project::load_config(app.root())) {
        if (const auto answer = build::turn_ends(app.root(), *cfg, standard_input()); !answer.empty()) std::cout << answer << "\n";
      }
      return;
    }
    const auto root = app.root();
    setup_logging(app, root, false);
    const auto d = check_and_keep(root, since, {});
    if (!d) die(d.error().message);
    std::cout << (as_json ? build::to_json(*d) + "\n" : build::to_text(*d));
    if (!d->ok()) std::exit(1);
  });
});

}  // namespace

}  // namespace kk::cli
