// karkas now — where the work stands, for a person or a chat that starts anew (docs/adr/0087).
#include <iostream>

#include "app.hpp"
#include "kk/core/now.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/project_files.hpp"
#include "kk/index/views.hpp"

namespace kk::cli {
namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("now", "where the work stands (at most 3 KB): goal, state, tickets, decisions, what was tried, the next step, "
                                        "the blocks; with an option, adds a line only you know");
  static std::string decided, tried, next, done;
  static bool hook = false;
  cmd->add_option("--decided", decided, "a decision that holds from now on");
  cmd->add_option("--tried", tried, "a way that failed, and why");
  cmd->add_option("--next", next, "the next step; replaces the one before");
  cmd->add_option("--done", done, "the task that is finished now; clears what was tried and the next step");
  cmd->add_flag("--hook", hook, "for the SessionStart hook of Claude Code (karkas ai connect claude): nothing outside a project");
  cmd->callback([&app] {
    if (hook && app.project_opt.empty() && !core::find_project_root(fs::current_path())) return;
    auto root = app.root();
    setup_logging(app, root, false);
    core::NowNotes add;
    if (!decided.empty()) add.decided.push_back(decided);
    if (!tried.empty()) add.tried.push_back(tried);
    if (!done.empty()) add.done.push_back(done);
    add.next = next;
    if (!add.empty()) {
      if (auto r = core::note_now(root, add); !r) die(r.error().message);
      return;
    }
    if (hook) {
      std::cout << "Where the work on this Karkas project stands (kk_now or `karkas now`, made by the program). It is for your "
                   "information: do what the user asks, do not start on `next` by yourself.\n";
    }
    std::cout << index::Views(*open_index(root)).now();
  });
});

}  // namespace
}  // namespace kk::cli
