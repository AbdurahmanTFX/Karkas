// karkas test [<block>] — build and run tests without a model (8, 12); also behind kk_run_tests.
#include <fmt/format.h>

#include <algorithm>
#include <expected>
#include <iostream>
#include <map>
#include <system_error>

#include "app.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/build_files.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::cli {

bool have_test_pipeline() { return true; }

namespace {

// The CMake files of the project, with their texts.
std::map<fs::path, std::string> build_lists(const fs::path& root) {
  std::map<fs::path, std::string> out;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (ec) break;
    const auto name = it->path().filename().string();
    if (it->is_directory(ec)) {
      if (name.starts_with(".") || project::is_build_dir(it->path())) it.disable_recursion_pending();
    } else if (name == "CMakeLists.txt" || name.ends_with(".cmake")) {
      if (auto text = base::read_file(it->path())) out[it->path()] = std::move(*text);
    }
  }
  return out;
}

// A list that takes the files of blocks by a glob may still not say where their headers are.
bool misses_a_header(const build::TestRun& run) {
  return !run.build_ok && std::ranges::any_of(run.errors, [](const std::string& e) { return base::contains(e, "No such file or directory") && base::contains(e, ".h"); });
}

// No target of the project's own CMakeLists.txt has the named block: Karkas writes it in and builds again (docs/adr/0121). A program that does not
// build any more with it gets back the list it had. One that did not build before either keeps the block: the errors that come now are its own,
// unless the same function is there twice or CMake cannot read the list.
void enter_and_test(const fs::path& root, const std::string& block, build::TestService& svc, build::TestRun& run) {
  const auto schema = project::load_schema(root);
  if (!schema) return;
  std::vector<std::string> files;
  for (const auto& f : analysis::collect_code_files(*schema)) {
    const auto* of = schema->find(f.block);
    if (of != nullptr && !of->external() && f.role == "impl" && !f.skeleton && project::Schema::is_under(block, f.block)) files.push_back(f.path);
  }
  const auto before = build_lists(root);
  if (const auto list = before.find(root / "CMakeLists.txt"); list == before.end() || base::contains(list->second, "\n# karkas-hash:")) return;  // Karkas makes it anew
  const auto added = build::add_sources_to_build(root, files);
  if (added.empty()) {
    if (!run.build_ok) return;
    run.text += "Karkas cannot tell which target it belongs to, or its files are only stubs yet: write it into the list of the one that uses it\n";
    return;
  }
  const auto written = build_lists(root);
  auto again = svc.build_and_test({block});
  const auto spoiled = [&] {
    return std::ranges::any_of(again->errors, [](const std::string& e) { return base::contains(e, "multiple definition") || base::contains(e, "duplicate symbol") || base::contains(e, "CMake Error"); });
  };
  if (again && again->cut.empty() && (again->build_ok || (!run.build_ok && !spoiled()))) {
    again->text = "Karkas wrote into the project's build: " + base::join(added, "; ") + "\n" + again->text;
    run = std::move(*again);
    return;
  }
  bool mine = true;  // a build takes minutes: what somebody changed in the list meanwhile is not thrown away
  for (const auto& [file, text] : before) {
    const auto now = base::read_file(file).value_or("");
    if (now == text) continue;
    if (const auto w = written.find(file); w != written.end() && w->second == now) (void)base::write_file(file, text);
    else mine = false;
  }
  const auto errors = again ? again->build_summary : again.error().message;
  if (auto back = svc.build_and_test({block}); back && !base::cancelled()) run = std::move(*back);  // the program that was there, and what is known of it
  run.text += fmt::format("Karkas tried it with {}, and the program does not build so; {}:\n{}\n", base::join(added, "; "),
                          mine ? "CMakeLists.txt is as it was" : "somebody changed the list meanwhile, so it was left as it is now: look at it", errors);
}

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
  if (!labels.empty() && r->cut.empty() && (base::contains(r->text, "NOT IN THE PROGRAM: no target") || misses_a_header(*r))) enter_and_test(root, block, svc, *r);
  return std::move(*r);
}

}  // namespace

std::string run_tests_text(const fs::path& root, const std::string& block) {
  auto r = run_block_tests(root, block, true);
  return r ? r->text : r.error();
}

// kk_run_tests: the summary, then the failing blocks that already have an open bug ticket and those
// without one (docs/adr/0050).
std::string mcp_run_tests_text(const fs::path& root, const std::string& block) {
  auto r = run_block_tests(root, block);
  if (!r) return r.error();
  if (!r->build_ok || !r->cut.empty()) return r->text;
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
    stop_gently();  // the window stops this command alone: its tests have to end with it
    auto r = run_block_tests(root, block, !no_probes);
    std::cout << (r ? r->text : r.error());
    if (base::cancel_requested()) std::exit(1);
    auto idx = open_index(root);
    auto st = analysis::Views(*idx).status(block);
    if (st) std::cout << *st;
    if (!r || !r->ok) std::exit(1);
  });
});

}  // namespace
}  // namespace kk::cli
