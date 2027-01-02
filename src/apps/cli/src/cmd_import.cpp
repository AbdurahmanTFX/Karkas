// karkas import — existing code comes under Karkas without moving files: one box that is cut when a task needs it (docs/adr/0124), or with
// --whole a map of blocks (stage 11, docs/adr/0009). Where a person approves changes the new cards wait for them.
#include <fmt/format.h>

#include <iostream>

#include "app.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/import.hpp"

namespace kk::cli {
namespace {

AutoRegister reg_import([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("import", "takes existing code under Karkas: one block over all of it, one over each library of others; a task cuts out what it needs (files stay in place)");
  static bool apply = false;
  static bool dry_run = false;
  static std::vector<std::string> exclude;
  cmd->add_flag("--apply", apply, "write the cards at once instead of proposing a change");
  cmd->add_flag("--dry-run", dry_run, "only show what would be created");
  cmd->add_option("--exclude", exclude, "a folder (project-relative) nobody works on: a closed block; can be repeated");
  static bool whole = false, box = false;
  cmd->add_flag("--whole", whole, "cut all code into blocks at once: C/C++, Python, JavaScript/TypeScript, Go, Rust, shell and the other known languages. The default where "
                                  "agents of Karkas work ([agents] mode api or mcp), they need blocks to work in");
  cmd->add_flag("--box", box, "one block over all code. The default in mode tool");
  static bool no_cluster = false;
  cmd->add_flag("--no-cluster", no_cluster, "with --whole: keep big folders whole instead of cutting them into groups of related modules (ADR 0060)");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    edit::ImportOptions opts;
    const auto cfg = project::load_config(root);
    if (!cfg) die(cfg.error().message);
    if (whole && box) die("--whole or --box, not both");
    opts.whole = whole || (!box && !cfg->tool());
    opts.cluster = !no_cluster;
    opts.exclude = exclude;
    auto plan = edit::plan_import(root, opts);
    if (!plan) die(plan.error().str());
    if (plan->blocks.empty()) {
      std::cout << "nothing to import: every code file already belongs to a block\n";
      return;
    }
    std::cout << edit::describe_plan(*plan);
    if (dry_run) return;
    if (apply || (cfg->tool() && cfg->auto_approve)) {
      auto r = edit::apply_diff(root, plan->diff);
      if (!r) die(r.error().str());
      if (!r->issues.empty()) {
        std::string text;
        for (const auto& i : r->issues) text += "  " + i.str() + "\n";
        die("the imported schema does not pass the checks:\n" + text);
      }
      std::cout << fmt::format("\nwrote {} cards; see them with karkas gui or karkas view\n", r->files.size());
      return;
    }
    edit::ChangeStore store(root);
    auto c = store.create("import", fmt::format("karkas import: {} blocks over {} existing files", plan->blocks.size(), plan->files.size()),
                          plan->diff);
    if (!c) die(c.error().str());
    std::cout << fmt::format("\nproposed {}: review it in karkas gui (tab Changes) or with karkas change show {}\n"
                             "approve: karkas approve {}   reject: karkas change reject {}\n",
                             c->id, c->id, c->id, c->id);
  });
});

}  // namespace
}  // namespace kk::cli
