// karkas brief [block] [--role] [--task] and karkas review <block>: the order for a subagent, with a role
// (docs/adr/0126), and what to check before accepting its work (docs/adr/0018), the same texts as kk_brief / kk_review.
#include <iostream>

#include "app.hpp"
#include "kk/agents/brief.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::cli {
namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  static std::string block, task, role;
  auto* brief = cli.add_subcommand("brief", "the order for a subagent: its role, the block, [fill] lines for who hands it over (nothing named: the roles there are)");
  brief->add_option("block", block, "block to hand over (architect, finder and designer: also a group, or none for the whole project)");
  brief->add_option("--role", role, "architect | worker | tester | checker | finder | designer | a role of .karkas/roles");
  brief->add_option("--task", task, "the task, as a start");
  brief->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto cfg = project::load_config(root);
    if (!cfg) die(cfg.error().str());
    auto schema = project::load_schema(root);
    if (!schema) die(schema.error().str());
    auto idx = open_index(root);
    auto r = agents::make_brief(root, *schema, *cfg, idx->snapshot(), idx->runs(), block, task, role);
    if (!r) die(r.error().message);
    std::cout << *r;
  });
  auto* review = cli.add_subcommand("review", "what to check before accepting the work on a block");
  review->add_option("block", block, "block whose work you review")->required();
  review->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto schema = project::load_schema(root);
    if (!schema) die(schema.error().str());
    auto idx = open_index(root);
    auto r = agents::make_review(root, *schema, idx->snapshot(), block);
    if (!r) die(r.error().message);
    std::cout << *r;
  });
});

}  // namespace
}  // namespace kk::cli
