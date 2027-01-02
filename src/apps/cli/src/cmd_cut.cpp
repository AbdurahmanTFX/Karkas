// karkas cut — a part of the uncut code becomes a block of its own (docs/adr/0124); kk_cut of the MCP server does the same.
#include <iostream>
#include <string>
#include <vector>

#include "app.hpp"
#include "kk/edit/cut.hpp"
#include "project_tools.hpp"

namespace kk::cli {

namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("cut", "takes files, folders or functions out of the uncut code as a block of their own and says what crosses its border (files stay in place)");
  static std::vector<std::string> what;
  static std::string id, purpose;
  static bool dry_run = false;
  cmd->add_option("what", what, "files, folders or functions; a function stands for its file")->required();
  cmd->add_option("--id", id, "name of the block; without it by the first file");
  cmd->add_option("--purpose", purpose, "what it is for, one line; without it its first comment");
  cmd->add_flag("--dry-run", dry_run, "only show the border");
  cmd->callback([&app] {
    const auto root = app.root();
    setup_logging(app, root, false);
    if (dry_run) {
      const auto cut = edit::plan_cut(root, {what, id, purpose});
      if (!cut) die(cut.error().message);
      std::cout << edit::to_text(*cut);
      return;
    }
    const auto said = cut_piece(root, "karkas cut", what, id, purpose);
    if (!said) die(said.error().message);
    std::cout << *said;
  });
});

}  // namespace

}  // namespace kk::cli
