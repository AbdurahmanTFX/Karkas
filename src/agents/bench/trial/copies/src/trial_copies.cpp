#include "kk/agents/trial_copies.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <random>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kMostPatch = std::size_t{64} << 20;
constexpr std::size_t kTail = 4000;
constexpr int kRepeats = 3;  // of a check that passes

using Env = std::map<std::string, std::string>;

Result<std::string> git(const fs::path& dir, std::vector<std::string> args, Env env = {}) {
  std::vector<std::string> argv = {"git", "-c", "core.quotePath=false", "-c", "core.autocrlf=false", "-c", "commit.gpgsign=false", "-c", "core.hooksPath=", "-C", dir.string()};
  argv.insert(argv.end(), std::make_move_iterator(args.begin()), std::make_move_iterator(args.end()));
  base::RunOptions o;
  o.argv = std::move(argv);
  o.errors_apart = true;  // what git says to its user is no part of the answer
  o.cwd = dir;
  o.timeout = std::chrono::minutes(10);
  o.max_output = kMostPatch;
  o.env = std::move(env);
  auto r = base::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return fail("git", base::truncate_utf8(base::trim(r->complaint()), 600));
  return std::move(r->output);
}

VoidResult commit(const fs::path& copy, const std::string& title) {
  if (auto r = git(copy, {"add", "-A", "-f"}); !r) return std::unexpected(r.error());
  auto r = git(copy, {"-c", "user.name=trial", "-c", "user.email=trial@localhost", "commit", "-q", "--allow-empty", "--no-verify", "-m", title});
  if (!r) return std::unexpected(r.error());
  return {};
}

// The files of a commit written below `to`, with an index of their own: the repository is only read.
class Export {
 public:
  Export(fs::path repository, fs::path to) : repository_(std::move(repository)), to_(std::move(to)), index_(to_.string() + ".index") {}
  Export(const Export&) = delete;
  Export& operator=(const Export&) = delete;
  ~Export() {
    std::error_code ec;
    fs::remove(index_, ec);
  }
  VoidResult open(const std::string& commit) {
    if (commit.empty() || commit.starts_with('-')) return fail("trial", "a commit, not '" + commit + "'");
    auto r = git(repository_, {"read-tree", commit}, env());
    if (!r) return std::unexpected(r.error());
    return {};
  }
  VoidResult write(std::vector<std::string> paths = {}) {
    std::vector<std::string> args = {"checkout-index", "--force", "--prefix=" + to_.generic_string() + "/"};
    if (paths.empty()) {
      args.emplace_back("--all");
    } else {
      args.emplace_back("--");
      args.insert(args.end(), paths.begin(), paths.end());
    }
    auto r = git(repository_, std::move(args), env());
    if (!r) return std::unexpected(r.error());
    return {};
  }
  [[nodiscard]] bool has(const std::string& path) const {
    const auto r = git(repository_, {"ls-files", "--cached", "--", path}, env());
    return r && !base::trim(*r).empty();
  }

 private:
  [[nodiscard]] Env env() const { return {{"GIT_INDEX_FILE", index_.string()}}; }
  fs::path repository_, to_, index_;
};

fs::path fresh(const fs::path& work, const std::string& name) {
  static thread_local std::mt19937_64 rng{std::random_device{}()};
  return work / fmt::format("{}-{:08x}", name, static_cast<std::uint32_t>(rng()));
}

// Removes a copy of the stand when it is not needed any more.
struct Gone {
  fs::path dir;
  ~Gone() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
};

TrialCheck run_check(const TrialPlan& plan, const fs::path& dir, const TrialTask& task, const fs::path& copy) {
  base::RunOptions o;
  o.argv = task.check.empty() ? base::shell_argv(plan.check) : std::vector<std::string>{"sh", fs::absolute(dir / task.check).string()};
  o.cwd = copy;
  o.timeout = std::chrono::minutes(plan.check_minutes);
  auto r = base::run(o);
  TrialCheck out;
  if (!r) {
    out.tail = r.error().message;
    return out;
  }
  out.passed = r->ok();
  out.seconds = std::chrono::duration<double>(r->duration).count();
  const auto text = base::trim(r->output);
  out.tail = std::string(text.substr(text.size() > kTail ? text.size() - kTail : 0));
  if (r->timed_out) out.tail += fmt::format("\nstopped after {} minutes", plan.check_minutes);
  return out;
}

// The tests as they are in the commit that solved the task; those it removed are gone.
VoidResult lay_tests(const TrialPlan& plan, const TrialTask& task, const fs::path& copy) {
  Export e(plan.repository, copy);
  if (auto r = e.open(task.commit); !r) return r;
  std::vector<std::string> there;
  for (const auto& t : task.tests) {
    if (e.has(t)) {
      there.push_back(t);
    } else {
      std::error_code ec;
      fs::remove(copy / t, ec);
    }
  }
  return there.empty() ? VoidResult{} : e.write(there);
}

Result<fs::path> before_task(const TrialPlan& plan, const TrialTask& task, const fs::path& work) {
  auto copy = fresh(work, "check-" + task.id);
  if (auto r = copy_at(plan.repository, task.commit + "^", copy); !r) return std::unexpected(r.error());
  return copy;
}

// What git wrote with -z.
std::vector<std::string> names_of(const std::string& text) {
  std::vector<std::string> out;
  for (std::size_t from = 0; from < text.size();) {
    const auto end = std::min(text.find('\0', from), text.size());
    out.push_back(text.substr(from, end - from));
    from = end + 1;
  }
  return out;
}

// Folders of the root that only the stand made, the index of another tool: its server writes there while the side works. A folder
// with cards is none, a side may put code beside them.
std::set<std::string> made_by_stand(const std::vector<std::string>& ours, const std::vector<std::string>& of_repository) {
  std::set<std::string> out, cards;
  for (const auto& name : ours) {
    const auto end = name.find('/');
    if (end == std::string::npos || std::ranges::contains(of_repository, name.substr(0, end))) continue;
    (name.ends_with(".ksl") ? cards : out).insert(name.substr(0, end));
  }
  for (const auto& c : cards) out.erase(c);
  return out;
}

std::string last_line(const std::string& text) {
  const auto lines = base::split(text, '\n');
  return lines.empty() ? std::string("no output") : base::truncate_utf8(lines.back(), 200);
}

}  // namespace

VoidResult copy_at(const fs::path& repository, const std::string& at, const fs::path& to) {
  std::error_code ec;
  if (fs::exists(to, ec) && !fs::is_empty(to, ec)) return fail("trial", to.string() + " is there already");
  fs::create_directories(to, ec);
  if (ec) return fail("trial", fmt::format("cannot create {}: {}", to.string(), ec.message()));
  Export e(repository, to);
  if (auto r = e.open(at); !r) return r;
  if (auto r = e.write(); !r) return r;
  if (auto r = git(to, {"init", "-q", "-b", "main"}); !r) return std::unexpected(r.error());
  return commit(to, "the repository");
}

VoidResult lay_over(const fs::path& copy, const fs::path& cards) {
  std::error_code ec, failed;
  for (fs::recursive_directory_iterator it(cards, ec), end; it != end; it.increment(ec)) {
    if (!it->is_regular_file(failed) || it->path() == cards / "cost.json") continue;
    const auto to = copy / it->path().lexically_relative(cards);
    fs::create_directories(to.parent_path(), failed);
    fs::copy_file(it->path(), to, fs::copy_options::overwrite_existing, failed);
    if (failed) return fail("trial", fmt::format("cannot write {}: {}", to.string(), failed.message()));
  }
  if (ec) return fail("trial", fmt::format("cannot read {}: {}", cards.string(), ec.message()));
  return {};
}

VoidResult begin_work(const fs::path& copy) { return commit(copy, "the start of the work"); }

Result<TrialChange> change_in(const fs::path& copy) {
  // What stands between the repository and the start is of the stand, not of the side.
  const auto diff = git(copy, {"diff", "--name-only", "-z", "HEAD~1", "HEAD"});
  if (!diff) return std::unexpected(diff.error());
  const auto folders = git(copy, {"ls-tree", "-d", "--name-only", "-z", "HEAD~1"});
  if (!folders) return std::unexpected(folders.error());
  const auto ours = names_of(*diff);
  std::vector<std::string> paths = {"--", ".", ":(exclude,glob)**/*.ksl", ":(exclude).karkas", ":(exclude)karkas.toml"};
  for (const auto& name : ours) paths.push_back(":(exclude,literal)" + name);
  for (const auto& folder : made_by_stand(ours, names_of(*folders))) paths.push_back(":(exclude,literal)" + folder);
  auto with = [&](std::vector<std::string> args) {
    args.insert(args.end(), paths.begin(), paths.end());
    return git(copy, std::move(args));
  };
  if (auto r = with({"add", "-A"}); !r) return std::unexpected(r.error());
  auto patch = with({"diff", "--cached", "--binary", "--no-ext-diff", "--no-textconv", "HEAD"});
  if (!patch) return std::unexpected(patch.error());
  const auto names = with({"diff", "--cached", "--name-status", "--no-renames", "-z", "HEAD"});
  if (!names) return std::unexpected(names.error());
  TrialChange out;
  out.patch = std::move(*patch);
  const auto said = names_of(*names);  // "A", then the name
  for (std::size_t i = 0; i + 1 < said.size(); i += 2) {
    out.changed.push_back(said[i + 1]);
    if (said[i] == "A") out.added.push_back(said[i + 1]);
  }
  return out;
}

Result<TrialCheck> hidden_check(const TrialPlan& plan, const fs::path& dir, const TrialTask& task, const std::string& patch, const fs::path& work) {
  const auto copy = before_task(plan, task, work);
  if (!copy) return std::unexpected(copy.error());
  const Gone gone{*copy};
  if (!base::trim(patch).empty()) {
    const Gone file{copy->string() + ".patch"};
    if (auto r = base::write_file(file.dir, patch); !r) return std::unexpected(r.error());
    if (auto r = git(*copy, {"apply", "--binary", "--whitespace=nowarn", file.dir.string()}); !r) {
      return TrialCheck{.passed = false, .seconds = 0, .tail = "the change does not fit the code it began with: " + r.error().message};
    }
  }
  if (auto r = lay_tests(plan, task, *copy); !r) return std::unexpected(r.error());
  return run_check(plan, dir, task, *copy);
}

Result<std::string> wrong_with_check(const TrialPlan& plan, const fs::path& dir, const TrialTask& task, const fs::path& work) {
  if (task.tests.empty() && task.check.empty()) return "the commit changed no test and nobody wrote a check";
  const auto before = hidden_check(plan, dir, task, "", work);
  if (!before) return std::unexpected(before.error());
  if (before->passed) return "the check passes without the change";
  const auto copy = fresh(work, "solved-" + task.id);
  if (auto r = copy_at(plan.repository, task.commit, copy); !r) return std::unexpected(r.error());
  const Gone gone{copy};
  for (int i = 1; i <= kRepeats; ++i) {
    const auto after = run_check(plan, dir, task, copy);
    if (!after.passed) return fmt::format("the check fails with the change (run {} of {}): {}", i, kRepeats, last_line(after.tail));
  }
  return std::string();
}

VoidResult take_cards(const fs::path& dir) {
  const auto from = dir / "base", to = dir / "cards";
  std::error_code ec;
  if (fs::exists(to, ec)) return fail("trial", to.string() + " is there already");
  if (!fs::exists(from / "project.ksl", ec)) return fail("trial", fmt::format("{} is no project of Karkas yet: karkas import, karkas spec mark there", from.string()));
  auto idx = analysis::Index::open(from);
  if (!idx) return std::unexpected(idx.error());
  if (auto r = (*idx)->update(); !r) return std::unexpected(r.error());
  json cost = {{"usd", 0.0}, {"input", 0}, {"output", 0}, {"cache_read", 0}, {"cache_write", 0}, {"runs", 0}, {"of_role", json::object()}};
  auto add = [&](const char* key, auto value) { cost[key] = cost[key].get<decltype(value)>() + value; };
  for (const auto& r : (*idx)->runs()) {
    add("usd", r.cost_usd);
    add("input", r.input_tokens);
    add("output", r.output_tokens);
    add("cache_read", r.cache_read_tokens);
    add("cache_write", r.cache_write_tokens);
    add("runs", 1);
    cost["of_role"][r.role] = cost["of_role"].value(r.role, 0.0) + r.cost_usd;
  }
  std::error_code walk;
  for (fs::recursive_directory_iterator it(from, walk), end; it != end; it.increment(walk)) {
    const auto& p = it->path();
    if (it->is_directory(ec) && (p.filename() == ".karkas" || p.filename() == ".git")) {
      it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file(ec) || (p.extension() != ".ksl" && p != from / "karkas.toml")) continue;
    auto text = base::read_file(p);
    if (!text) return std::unexpected(text.error());
    if (auto r = base::write_file(to / p.lexically_relative(from), *text); !r) return r;
  }
  if (walk) return fail("trial", fmt::format("cannot read {}: {}", from.string(), walk.message()));
  return base::write_file(to / "cost.json", base::dump_json(cost, 2) + "\n");
}

}  // namespace kk::agents
