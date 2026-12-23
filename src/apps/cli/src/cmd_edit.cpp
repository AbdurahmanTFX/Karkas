// karkas edit — deterministic schema edits from the command line (the operations of the GUI,
// stage 9): add-group, move, rename, purpose, remove, batch. Each edit is checked and applied at once;
// --dry-run shows the card diff only (ADR 0015).
#include <fmt/format.h>

#include <iostream>
#include <iterator>

#include "app.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/edit.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::cli {
namespace {

void run_edit(const fs::path& root, const Result<edit::EditOp>& op, bool dry_run) {
  if (!op) die(op.error().message);
  if (dry_run) {
    std::cout << edit::preview_edit(root, *op);
    return;
  }
  auto a = edit::apply_edit(root, *op);
  if (!a) die(a.error().message);
  std::cout << op->title << " (" << a->files.size() << " cards written)\n";
}

project::Schema load(const fs::path& root) {
  auto s = project::load_schema(root);
  if (!s) die(s.error().str());
  return *s;
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("edit", "schema edits: add-group | move | rename | purpose | remove (checked, applied at once)");
  cmd->require_subcommand(1);
  static bool dry_run = false;
  static std::string id, target;
  cmd->add_flag("--dry-run", dry_run, "show the card diff without writing");
  auto root = [&app] {
    auto r = app.root();
    setup_logging(app, r, false);
    return r;
  };

  auto* add = cmd->add_subcommand("add-group", "new group <parent>.<name> (or <name> at the top level)");
  static std::string add_pos, add_flag;
  add->add_option("id", id, "id of the new group")->required();
  add->add_option("text", add_pos, "one English sentence");
  add->add_option("--purpose", add_flag, "one English sentence");
  add->callback([root] {
    std::string p = !add_flag.empty() ? add_flag : add_pos;
    if (base::trim(p).empty()) die("add-group requires a purpose (positional or --purpose)");
    auto r = root();
    auto pos = id.rfind('.');
    std::string parent = pos == std::string::npos ? "root" : id.substr(0, pos);
    std::string name = pos == std::string::npos ? id : id.substr(pos + 1);
    run_edit(r, edit::op_add_block(load(r), parent, name, project::BlockKind::Group, p, ""), dry_run);
  });

  auto* move = cmd->add_subcommand("move", "move a block (and its subtree) under a group; root = top level");
  move->add_option("id", id, "block to move")->required();
  move->add_option("parent", target, "group id or root")->required();
  move->callback([root] {
    auto r = root();
    run_edit(r, edit::op_move(load(r), id, target), dry_run);
  });

  auto* rename = cmd->add_subcommand("rename", "new name of a block in the same group");
  rename->add_option("id", id, "block")->required();
  rename->add_option("name", target, "new last segment of the id")->required();
  rename->callback([root] {
    auto r = root();
    run_edit(r, edit::op_rename(load(r), id, target), dry_run);
  });

  auto* purpose = cmd->add_subcommand("purpose", "replace the purpose of a block");
  static std::string set_pos, set_flag;
  purpose->add_option("id", id, "block")->required();
  purpose->add_option("text", set_pos, "one English sentence");
  purpose->add_option("--purpose", set_flag, "one English sentence");
  purpose->callback([root] {
    std::string p = !set_flag.empty() ? set_flag : set_pos;
    if (base::trim(p).empty()) die("purpose requires text (positional or --purpose)");
    auto r = root();
    run_edit(r, edit::op_set_purpose(load(r), id, p), dry_run);
  });

  static std::string script;
  auto* batch = cmd->add_subcommand("batch", "apply a script of edits in one go (one per line; - = stdin)");
  batch->add_option("script", script, "file with lines: add-group <id> \"purpose\" | move <id> <group|root> | "
                                      "rename <id> <name> | purpose <id> \"text\" | remove <id>")->required();
  batch->callback([root] {
    auto r = root();
    std::string script_text;
    if (script == "-") {
      script_text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    } else {
      auto t = base::read_file(script);
      if (!t) die(t.error().message);
      script_text = *t;
    }
    const auto res = dry_run ? edit::preview_edit_script(r, script_text) : edit::apply_edit_script(r, script_text);
    std::cout << res.preview << fmt::format("{} {} edits\n", dry_run ? "would apply" : "applied", res.applied);
    if (!res.error.empty()) die(res.error);
  });

  auto* remove = cmd->add_subcommand("remove", "remove a block without children (imported files stay on disk)");
  remove->add_option("id", id, "block")->required();
  remove->callback([root] {
    auto r = root();
    run_edit(r, edit::op_remove_block(load(r), id), dry_run);
  });
});

}  // namespace
}  // namespace kk::cli
