#include "base_tree.hpp"

#include <fmt/format.h>

#include <chrono>
#include <map>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "app.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/state.hpp"

namespace kk::cli {

Result<std::string> git_out(const fs::path& dir, std::vector<std::string> args, std::map<std::string, std::string> env) {
  std::vector<std::string> argv = {"git", "-C", dir.string()};
  argv.insert(argv.end(), args.begin(), args.end());
  base::RunOptions o;
  o.argv = std::move(argv);
  o.errors_apart = true;  // what git says to its user is no part of the answer
  o.cwd = dir;
  o.timeout = std::chrono::seconds(300);
  o.env = std::move(env);
  auto r = base::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return kk::fail("git", std::string(base::trim(r->complaint())));
  return std::string(base::trim(r->output));
}

BaseTree::~BaseTree() {
  if (!dir.empty()) base::remove_tree(dir);
}

VoidResult checkout_base(const fs::path& root, const std::string& ref, BaseTree& out) {
  if (ref.starts_with('-')) return kk::fail("check", "a commit, not an option: " + ref);
  auto top = git_out(root, {"rev-parse", "--show-toplevel"});
  if (!top) return kk::fail("check", "comparing with a commit needs the project in a git repository: " + top.error().message);
  auto prefix = git_out(root, {"rev-parse", "--show-prefix"});
  if (!prefix) return std::unexpected(prefix.error());
  auto commit = git_out(root, {"rev-parse", "--verify", "--quiet", ref + "^{commit}"});
  if (!commit || commit->empty()) return kk::fail("check", fmt::format("unknown base '{}': fetch it first (git fetch origin {})", ref, ref));
  out.commit = *commit;
  std::random_device rd;
  out.dir = fs::temp_directory_path() / fmt::format("karkas-base-{}-{:08x}", out.commit.substr(0, 10), rd());
  std::error_code ec;
  fs::create_directories(out.dir / "tree", ec);
  if (ec) return kk::fail("check", fmt::format("cannot create {}: {}", out.dir.string(), ec.message()));
  const std::map<std::string, std::string> env = {{"GIT_INDEX_FILE", (out.dir / "index").string()}};
  if (auto r = git_out(*top, {"read-tree", out.commit}, env); !r) return std::unexpected(r.error());
  if (auto r = git_out(*top, {"checkout-index", "--all", "--force", "--prefix=" + (out.dir / "tree").generic_string() + "/"}, env); !r) {
    return std::unexpected(r.error());
  }
  out.root = out.dir / "tree" / *prefix;
  if (out.has_project()) take_known_facts(root, out.root);
  return {};
}

void take_known_facts(const fs::path& from, const fs::path& to) {
  const auto known = project::karkas_dir(from) / "index.db";
  std::error_code ec;
  if (!fs::exists(known, ec)) return;
  if (auto idx = analysis::Index::open(to)) (void)(*idx)->take_facts(known);
}

}  // namespace kk::cli
