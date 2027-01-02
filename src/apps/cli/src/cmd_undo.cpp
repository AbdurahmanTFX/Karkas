// karkas snapshot, karkas undo (docs/adr/0122): the project as it was before a task, and the way back to it.
#include <fmt/format.h>

#include <algorithm>
#include <ctime>
#include <iostream>

#include "app.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/hold.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/project/project_files.hpp"

namespace kk::cli {

namespace {

std::string when(std::int64_t at) {
  const auto t = static_cast<std::time_t>(at);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char text[32];
  return std::strftime(text, sizeof text, "%d.%m. %H:%M", &tm) > 0 ? text : "";
}

std::string named(const std::vector<std::string>& files, const char* mark) {
  std::string out;
  for (std::size_t i = 0; i < files.size() && i < 20; ++i) out += fmt::format("  {} {}\n", mark, files[i]);
  if (files.size() > 20) out += fmt::format("  {} {} more\n", mark, files.size() - 20);
  return out;
}

void list(const fs::path& root) {
  const auto all = edit::snapshots(root);
  if (!all) die(all.error().message);
  if (all->empty()) std::cout << "no snapshot yet: karkas snapshot makes one, and in a project where an AI works with Karkas each message makes one\n";
  for (const auto& s : *all) std::cout << fmt::format("{}  {}  {} files  {}\n", s.id, when(s.at), s.files, s.label);
}

// The project somebody stands in. One that lost its project.ksl is known by its snapshots.
fs::path kept_project(const App& app) {
  if (!app.project_opt.empty()) return app.root();
  std::error_code ec;
  for (auto dir = base::normalize(fs::current_path()); !fs::exists(dir / "project.ksl", ec); dir = dir.parent_path()) {
    if (const auto all = edit::snapshots(dir); all && !all->empty()) return dir;
    if (dir == dir.parent_path()) break;
  }
  return app.root();
}

AutoRegister reg_snapshot([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("snapshot", "keeps the project as it is now, outside of it; karkas undo brings it back");
  static std::string label;
  static bool hook = false;
  cmd->add_option("label", label, "what you are about to do");
  cmd->add_flag("--hook", hook, "the hook of Claude Code before each message (karkas ai connect claude): says nothing");
  cmd->callback([&app] {
    if (hook) {
      if (is_handed()) return;  // the project was kept before the work was handed on
      if (!app.project_opt.empty() || project::find_project_root(fs::current_path())) {
        if (const auto said = build::message_came(app.root(), standard_input()); !said.empty()) std::cout << said << "\n";
      }
      return;
    }
    const auto s = edit::take_snapshot(app.root(), label, is_handed() ? "hand" : "");
    if (!s) die(s.error().message);
    std::cout << fmt::format("{}: {} files\n", s->id, s->files);
    if (!s->left_out.empty()) std::cout << "not in it, over 50 MB or nobody may read them: " << base::join(s->left_out, ", ") << "\n";
  });
});

AutoRegister reg_undo([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("undo", "makes the project what it was before the last task; what is there now is kept and can be brought back the same way");
  static std::string id;
  static bool only_list = false;
  cmd->add_option("snapshot", id, "S-0003: go back to this one");
  cmd->add_flag("--list", only_list, "the snapshots there are, the newest first");
  cmd->callback([&app] {
    const auto root = kept_project(app);
    if (only_list) return list(root);
    if (id.empty()) {
      const auto to = edit::undo_target(root);
      if (!to) die(to.error().message);
      if (to->empty()) {
        std::cout << "nothing to undo: the project is what the snapshots hold (karkas undo --list)\n";
        return;
      }
      id = *to;
    }
    const auto r = edit::restore(root, id);
    if (!r) die(r.error().message);
    std::cout << fmt::format("the project is what it was in {}: {} file{} changed\n", r->from, r->files.count(), r->files.count() == 1 ? "" : "s")
              << named(r->files.edited, "back:") << named(r->files.removed, "back, was deleted:") << named(r->files.added, "gone, was new:");
    if (!r->untouched.empty()) std::cout << "left as they are, over 50 MB or nobody may read them: " << base::join(r->untouched, ", ") << "\n";
    std::cout << "the way back: karkas undo " << r->before << "\n";
  });
});

}  // namespace

}  // namespace kk::cli
