// karkas export (docs/adr/0115): the project, or a block with what it uses, as a zip.
#include <fmt/format.h>

#include <iostream>

#include "app.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/export.hpp"

namespace kk::cli {
namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("export", "the project as a zip, or a block with the blocks it uses (ADR 0115)");
  static std::string file;
  static edit::ExportChoice choice;
  cmd->add_option("file", file, "the archive; without it <name>.zip beside the folder of the project");
  auto* block = cmd->add_option("--block", choice.block, "this block with everything inside it and the blocks it uses, not the project");
  cmd->add_flag("--all", choice.everything, "the whole folder: what .gitignore leaves out, the history of git and the build too")->excludes(block);
  cmd->callback([&app] {
    const auto what = edit::going_out(app.root(), choice);
    if (!what) die(what.error().str());
    const auto to = file.empty() ? edit::export_file(app.root(), *what) : std::filesystem::absolute(file);
    const auto r = edit::export_zip(app.root(), *what, to);
    if (!r) die(r.error().str());
    std::cout << fmt::format("{}: {} files, {}\n", to.string(), r->files, edit::size_text(r->bytes));
    if (!what->used.empty()) std::cout << "used by it, so in it too: " << base::join(what->used, ", ") << "\n";
    if (!what->secrets.empty()) std::cout << "look at these before you send it, they may hold keys: " << base::join(what->secrets, ", ") << "\n";
  });
});

}  // namespace
}  // namespace kk::cli
