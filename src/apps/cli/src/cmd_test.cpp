// karkas test [<block>] — build and run tests without a model (8, 12); also behind kk_run_tests.
#include <fmt/format.h>

#include <expected>
#include <iostream>

#include "app.hpp"
#include "kk/analysis/views.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::cli {

bool have_test_pipeline() { return true; }

namespace {

// Builds and runs the tests of `block` ("" / "all" / "root": every test); the text of an error on failure.
std::expected<build::TestRun, std::string> run_block_tests(const fs::path& root, const std::string& block, bool probes = true) {
  auto cfg = project::load_config(root);
  if (!cfg) return std::unexpected(cfg.error().str() + "\n");
  build::TestService svc(root, *cfg);
  svc.set_probes(probes);
  std::vector<std::string> labels;
  if (!block.empty() && block != "all" && block != "root") labels.push_back(block);
  auto r = svc.build_and_test(labels);
  if (!r) return std::unexpected(r.error().message + "\n");
  return std::move(*r);
}

}  // namespace

std::string run_tests_text(const fs::path& root, const std::string& block) {
  auto r = run_block_tests(root, block, true);
  if (!r) return r.error();
  return r->build_ok ? r->text : "build failed\n" + r->build_summary + "\n";
}

// kk_run_tests: the summary, then the failing blocks that already have an open bug ticket and those
// without one (docs/adr/0050).
std::string mcp_run_tests_text(const fs::path& root, const std::string& block) {
  auto r = run_block_tests(root, block);
  if (!r) return r.error();
  if (!r->build_ok) return "build failed\n" + r->build_summary + "\n";
  std::vector<std::string> failing;
  for (const auto& b : r->blocks) {
    auto short_of = [](const build::Counts& c) { return c.pass < c.total; };
    if (b.build_failed || !b.failures.empty() || short_of(b.contract) || short_of(b.unit) || short_of(b.integration)) {
      failing.push_back(b.block);
    }
  }
  if (failing.empty()) {
    // Nothing fails: one line instead of one a block (docs/adr/0088).
    constexpr std::size_t kShort = 3;
    int total = 0;
    for (const auto& b : r->blocks) total += b.contract.total + b.unit.total + b.integration.total;
    if (total == 0 || r->blocks.size() <= kShort) return r->text;
    return fmt::format("build ok; all {} tests of {} blocks pass\n", total, r->blocks.size());
  }
  auto schema = project::load_schema(root);
  if (!schema) return r->text;
  auto bugs = project::open_bugs(project::TicketStore(root), *schema);
  if (!bugs) return r->text;
  return r->text + project::known_failures_text(failing, *bugs, *schema);
}

namespace {

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("test", "build and run the tests of the project or of a block subtree (no model)");
  static std::string block;
  static bool no_probes = false;
  cmd->add_option("block", block, "block id (ctest label); default: all tests");
  cmd->add_flag("--no-probes", no_probes, "do not set KARKAS_PROBE_DIR for the test run");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto r = run_block_tests(root, block, !no_probes);
    std::string text = !r ? r.error() : (r->build_ok ? r->text : "build failed\n" + r->build_summary + "\n");
    std::cout << text;
    auto idx = open_index(root);
    auto st = analysis::Views(*idx).status(block);
    if (st) std::cout << *st;
    if (text.starts_with("build failed") || text.find("\nfail ") != std::string::npos || text.starts_with("fail ")) std::exit(1);
  });
});

}  // namespace
}  // namespace kk::cli
