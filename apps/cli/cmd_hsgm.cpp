// karkas hsgm [measurement] (ADR 0049): experimental read-only measurements of a code project
// from its index — what the tests can tell apart, how true the views are, how far a change spreads.
#include <iostream>

#include "app.hpp"
#include "kk/hsgm/cluster.hpp"
#include "kk/hsgm/consistency.hpp"
#include "kk/hsgm/diag.hpp"
#include "kk/hsgm/propagation.hpp"
#include "kk/hsgm/structure.hpp"
#include "kk/hsgm/summary.hpp"
#include "kk/hsgm/views.hpp"
#include "kk/hsgm/width.hpp"
#include "kk/index/index.hpp"

namespace kk::cli {
namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("hsgm", "experimental HSGM measurements (ADR 0049, 0058, 0060): diag views propagation consistency width structure cluster");
  static std::string what;
  cmd->add_option("measurement", what, "diag | views | propagation | consistency | width | structure | cluster (none: a summary)");
  static std::string target;
  cmd->add_option("target", target, "cluster: the group whose children to cut into sub-groups (root = the top level)");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto idx = open_index(root);
    auto in = hsgm::gather(*idx);
    if (!in) die(in.error().str());
    if (!hsgm::is_code_project(*in)) {
      std::cout << "hsgm: not a code project\n";
      return;
    }
    if (what.empty()) {
      std::cout << hsgm::summary(*in);
      return;
    }
    if (what == "diag") {
      std::cout << hsgm::to_text(hsgm::diag(*in));
      return;
    }
    if (what == "views") {
      std::cout << hsgm::to_text(hsgm::views(*in));
      return;
    }
    if (what == "propagation") {
      std::cout << hsgm::to_text(hsgm::propagation(*in));
      return;
    }
    if (what == "consistency") {
      std::cout << hsgm::to_text(hsgm::consistency(*in));
      return;
    }
    if (what == "width") {
      std::cout << hsgm::to_text(hsgm::width(*in));
      return;
    }
    if (what == "cluster") {
      std::cout << hsgm::edit_script(hsgm::propose_clusters(*in, target.empty() ? std::string("root") : target));
      return;
    }
    if (what == "structure") {
      std::cout << hsgm::to_text(hsgm::structure(*in));
      return;
    }
    die("unknown measurement '" + what + "': diag views propagation consistency width structure cluster");
  });
});

}  // namespace
}  // namespace kk::cli
