// karkas check — KSL checks (4.6) and, when kk_code is available, drift checks (8.2).
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <random>

#include "app.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/remarks.hpp"
#include "kk/core/team.hpp"
#include "kk/core/tickets.hpp"
#include "kk/core/compare.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/index.hpp"
#include "kk/runner/runner.hpp"
#ifdef KK_HAVE_CODE
#include "kk/code/drift.hpp"
#endif

namespace kk::cli {

namespace {

// KSL checks and, with drift, the code checks. These come from the index, updated first: only files
// that changed are analyzed, and nothing is when nothing changed (ADR 0029; `karkas check` on
// Endless Sky 4.9 s -> 0.3 s). Without an index the code is analyzed here as before.
std::vector<core::Issue> schema_issues(const fs::path& root, const core::Schema& schema, bool drift);

// The checks of the pins (docs/adr/0059): E11, W10, W11 with the tickets of the project.
std::vector<core::Issue> pin_issues(const fs::path& root, const core::Schema& schema) {
  core::TicketStore store(root);
  return core::check_pins(
      schema, [&](std::string_view id) { auto t = store.load(id); return t && t->status.value == "closed"; }, core::today_date());
}

std::vector<core::Issue> current_issues(const fs::path& root, const core::Schema& schema, bool drift) {
  auto issues = schema_issues(root, schema, drift);
  auto pins = pin_issues(root, schema);
  issues.insert(issues.end(), pins.begin(), pins.end());
  auto remarks = core::check_remarks(root, schema);  // E12, W12 (docs/adr/0064)
  issues.insert(issues.end(), remarks.begin(), remarks.end());
  if (auto team = core::load_team(root); team && team->has_value()) {  // E13 (docs/adr/0065)
    auto t = core::check_team(**team, schema);
    issues.insert(issues.end(), t.begin(), t.end());
  } else if (!team) {
    issues.push_back(core::Issue{"E13", 'E', "", team.error().message, team.error().loc});
  }
  // A member's workspace (docs/adr/0065): only the member's blocks are theirs to fix; the neighbours there
  // are cards and api without the rest of the project.
  if (auto ws = core::load_workspace(root); ws && ws->has_value()) {
    const auto& w = **ws;
    std::vector<std::string> dirs;
    for (const auto& o : w.own) {
      if (const auto* b = schema.find(o)) dirs.push_back(b->dir);
    }
    std::erase_if(issues, [&](const core::Issue& i) {
      if (!i.block.empty()) return !w.owns(i.block);
      return std::none_of(dirs.begin(), dirs.end(), [&](const std::string& d) { return !d.empty() && i.loc.file.starts_with(d + "/"); });
    });
  }
  return issues;
}

std::vector<core::Issue> schema_issues(const fs::path& root, const core::Schema& schema, bool drift) {
#ifdef KK_HAVE_CODE
  if (drift) {
    if (auto idx = index::Index::open(root)) {
      if (auto st = (*idx)->update({false, analyzer()}); st) return (*idx)->issues();
    }
    auto issues = core::check_schema(schema);
    auto d = code::check_drift(schema);
    issues.insert(issues.end(), d.begin(), d.end());
    return issues;
  }
#else
  (void)root;
  (void)drift;
#endif
  return core::check_schema(schema);
}

}  // namespace

std::string check_text(const fs::path& root, bool drift, int* errors_out, bool quiet) {
  auto schema = core::load_schema(root);
  if (!schema) {
    if (errors_out != nullptr) *errors_out = 1;
    return schema.error().str() + "\n";
  }
  auto issues = current_issues(root, *schema, drift);
  int errors = 0;
  int warnings = 0;
  std::string out;
  for (const auto& i : issues) {
    (i.severity == 'E' ? errors : warnings)++;
    if (quiet && i.severity != 'E') continue;
    out += i.str() + "\n";
  }
  out += fmt::format("check: {} blocks, {} errors, {} warnings\n", schema->blocks.size(), errors, warnings);
  if (errors_out != nullptr) *errors_out = errors;
  return out;
}

std::string check_text(const fs::path& root, bool drift, int* errors) { return check_text(root, drift, errors, false); }

// kk_check: every error in full, warnings counted per code with two examples (a model rarely
// needs 140 heuristic warnings of an imported project; `karkas check` prints them all).
std::string check_summary(const fs::path& root) {
  auto schema = core::load_schema(root);
  if (!schema) return schema.error().str() + "\n";
  auto issues = current_issues(root, *schema, true);
  int errors = static_cast<int>(std::count_if(issues.begin(), issues.end(), [](const core::Issue& i) { return i.severity == 'E'; }));
  return core::issues_summary(issues) + fmt::format("check: {} blocks, {} errors, {} warnings{}\n", schema->blocks.size(), errors,
                                                     issues.size() - static_cast<std::size_t>(errors),
                                                     issues.size() > static_cast<std::size_t>(errors) ? " (all of them: karkas check)" : "");
}

namespace {

// --- --base: the project as a commit has it (ADR 0054) ---------------------------------------------

kk::Result<std::string> git(const fs::path& dir, std::vector<std::string> args, std::map<std::string, std::string> env = {}) {
  std::vector<std::string> argv = {"git", "-C", dir.string()};
  argv.insert(argv.end(), args.begin(), args.end());
  runner::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = dir;
  o.timeout = std::chrono::seconds(300);
  o.env = std::move(env);
  auto r = runner::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return kk::fail("git", std::string(core::trim(r->output)));
  return std::string(core::trim(r->output));
}

// The files of a commit in a temporary folder, through an index file of its own: the repository's index,
// working tree and worktree list are not touched. Removed when it goes out of scope.
struct BaseTree {
  fs::path dir;    // the temporary folder
  fs::path root;   // the project's root in it
  std::string commit;
  BaseTree() = default;
  BaseTree(const BaseTree&) = delete;
  BaseTree& operator=(const BaseTree&) = delete;
  ~BaseTree() {
    std::error_code ec;
    if (!dir.empty()) fs::remove_all(dir, ec);
  }
};

kk::VoidResult checkout_base(const fs::path& root, const std::string& ref, BaseTree& out) {
  auto top = git(root, {"rev-parse", "--show-toplevel"});
  if (!top) return kk::fail("check", "--base needs the project in a git repository: " + top.error().message);
  auto prefix = git(root, {"rev-parse", "--show-prefix"});
  if (!prefix) return std::unexpected(prefix.error());
  auto commit = git(root, {"rev-parse", "--verify", "--quiet", ref + "^{commit}"});
  if (!commit || commit->empty()) return kk::fail("check", fmt::format("unknown base '{}': fetch it first (git fetch origin {})", ref, ref));
  out.commit = *commit;
  std::random_device rd;
  out.dir = fs::temp_directory_path() / fmt::format("karkas-base-{}-{:08x}", out.commit.substr(0, 10), rd());
  std::error_code ec;
  fs::create_directories(out.dir / "tree", ec);
  if (ec) return kk::fail("check", fmt::format("cannot create {}: {}", out.dir.string(), ec.message()));
  const std::map<std::string, std::string> env = {{"GIT_INDEX_FILE", (out.dir / "index").string()}};
  if (auto r = git(*top, {"read-tree", out.commit}, env); !r) return std::unexpected(r.error());
  if (auto r = git(*top, {"checkout-index", "--all", "--force", "--prefix=" + (out.dir / "tree").generic_string() + "/"}, env); !r) {
    return std::unexpected(r.error());
  }
  out.root = out.dir / "tree" / *prefix;
  return {};
}

std::size_t errors_of(const std::vector<core::Issue>& v) {
  return static_cast<std::size_t>(std::count_if(v.begin(), v.end(), [](const core::Issue& i) { return i.severity == 'E'; }));
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("check", "check KSL cards and code drift");
  static bool no_drift = false;
  static bool quiet = false;
  static std::string base;
  static std::string format = "text";
  static std::string fail_on = "any";
  cmd->add_flag("--no-drift", no_drift, "only KSL checks (E/W), skip drift checks (D)");
  cmd->add_flag("-q,--quiet", quiet, "print errors only");
  cmd->add_option("--base", base,
                  "compare with this commit (a branch, tag or sha): the new and fixed issues and the schema changes, "
                  "e.g. before a push or in a pull request");
  cmd->add_option("--format", format, "text (default) or markdown (a pull request comment)")
      ->check(CLI::IsMember({"text", "markdown"}));
  cmd->add_option("--fail-on", fail_on, "exit 1 on: any error (default), new errors only (with --base), none")
      ->check(CLI::IsMember({"any", "new", "none"}));
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    if (base.empty() && format == "text") {
      int errors = 0;
      std::cout << check_text(root, !no_drift, &errors, quiet);
      if (errors > 0 && fail_on != "none") std::exit(1);
      return;
    }
    auto schema = core::load_schema(root);
    if (!schema) die(schema.error().str());
    core::CheckReport r;
    r.blocks = schema->blocks.size();
    r.issues = current_issues(root, *schema, !no_drift);
    // The base's folder is removed when the lambda returns, before any exit.
    auto compare = [&]() -> kk::VoidResult {
      BaseTree tree;
      if (auto c = checkout_base(root, base, tree); !c) return c;
      // A base without the project (it came with this change) has no blocks and no issues.
      core::Schema old;
      std::vector<core::Issue> old_issues;
      if (fs::exists(tree.root / "project.ksl")) {
        auto s = core::load_schema(tree.root);
        if (!s) return kk::fail("check", fmt::format("the project at {}: {}", base, s.error().str()));
        old = std::move(*s);
        old_issues = current_issues(tree.root, old, !no_drift);
      }
      r.has_base = true;
      r.base = base;
      r.base_commit = tree.commit;
      r.base_errors = errors_of(old_issues);
      r.base_warnings = old_issues.size() - r.base_errors;
      r.delta = core::compare_issues(old_issues, r.issues);
      r.schema = core::compare_schemas(old, *schema);
      return {};
    };
    if (!base.empty()) {
      if (auto c = compare(); !c) die(c.error().message);
    }
    const auto errors = errors_of(r.issues);
    if (format == "markdown") {
      std::cout << core::check_markdown(r);
    } else {
      std::cout << core::check_delta_text(r)
                << fmt::format("check: {} blocks, {} errors, {} warnings\n", r.blocks, errors, r.issues.size() - errors);
    }
    bool failed = fail_on == "any" ? errors > 0 : fail_on == "new" && (r.has_base ? errors_of(r.delta.added) > 0 : errors > 0);
    if (failed) std::exit(1);
  });
});

}  // namespace
}  // namespace kk::cli
