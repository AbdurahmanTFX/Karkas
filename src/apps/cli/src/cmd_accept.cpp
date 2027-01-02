// karkas accept — a person says that a piece of old code may behave in another way than before (docs/adr/0124). There is no tool of the MCP
// server for it: the AI asks, the person decides.
#include <iostream>
#include <string>

#include "app.hpp"
#include "kk/build/border.hpp"

namespace kk::cli {

namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("accept", "a piece cut out of old code may behave as it does now, for exactly this code and these tests of its border; karkas done holds the work with it otherwise");
  static std::string block;
  cmd->add_option("block", block, "the piece")->required();
  cmd->callback([&app] {
    const auto root = app.root();
    if (const auto ok = build::accept_border(root, block); !ok) die(ok.error().message);
    std::cout << block << ": accepted as it behaves now\n";
  });
});

}  // namespace

}  // namespace kk::cli
