// Team mode through git (docs/adr/0065).
#include "kk/code/team.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <set>

#include "kk/core/config.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/remarks.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/state.hpp"
#include "kk/runner/runner.hpp"

namespace kk::code {

namespace fs = std::filesystem;

namespace {

// The user's own git, in the user's environment: GIT_AUTHOR_* must reach it (a clean environment drops
// names that look like secrets, "auth" among them).
kk::Result<std::string> git(const fs::path& dir, std::vector<std::string> args, std::map<std::string, std::string> env = {}) {
  std::vector<std::string> argv = {"git", "-C", dir.string()};
  argv.insert(argv.end(), args.begin(), args.end());
  runner::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = dir;
  o.timeout = std::chrono::seconds(300);
  o.clean_env = false;
  o.env = std::move(env);
  auto r = runner::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return kk::fail("git", std::string(core::trim(r->output)));
  return std::string(core::trim(r->output));
}

kk::Result<core::Team> team_of(const fs::path& root) {
  auto t = core::load_team(root);
  if (!t) return std::unexpected(t.error());
  if (!t->has_value()) return kk::fail("team", "no team.ksl: karkas team init");
  return std::move(**t);
}

std::vector<core::Assignment> assignments_of(const core::Team& t, const std::string& member) {
  std::vector<core::Assignment> out;
  for (const auto& a : t.assignments) {
    if (a.member == member) out.push_back(a);
  }
  return out;
}

bool copy_into(const fs::path& from_root, const fs::path& to_root, const std::string& rel) {
  std::error_code ec;
  fs::create_directories((to_root / rel).parent_path(), ec);
  fs::copy_file(from_root / rel, to_root / rel, fs::copy_options::overwrite_existing, ec);
  return !ec;
}

std::vector<std::string> files_in(const fs::path& root, const std::string& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  if (!fs::is_directory(root / dir, ec)) return out;
  for (fs::recursive_directory_iterator it(root / dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    const auto& e = *it;
    if (e.is_regular_file(ec)) out.push_back(fs::relative(e.path(), root, ec).generic_string());
  }
  return out;
}

// What a member gets: per assigned subtree its boundary and files, and the manifest.
struct Given {
  std::vector<std::pair<core::Boundary, core::Projection>> parts;
  core::Workspace manifest;
};

kk::Result<Given> given_to(const fs::path& root, const std::string& member) {
  auto schema = core::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  auto team = team_of(root);
  if (!team) return std::unexpected(team.error());
  Given g;
  g.manifest.project = team->project;
  g.manifest.member = member;
  std::set<std::string> foreign;
  for (const auto& a : assignments_of(*team, member)) {
    auto b = core::boundary_of(*schema, a.block);
    auto p = core::projection_of(*schema, b);
    g.manifest.own.push_back(a.block);
    g.manifest.boundary.emplace_back(a.block, b.hash);
    g.manifest.exported.emplace_back(a.block, b.exported);
    foreign.insert(b.foreign.begin(), b.foreign.end());
    g.parts.emplace_back(std::move(b), std::move(p));
  }
  if (g.parts.empty()) return kk::fail("team", fmt::format("{} has no blocks: karkas team assign <block> {}", member, member));
  g.manifest.foreign.assign(foreign.begin(), foreign.end());
  auto head = git(root, {"rev-parse", "--short=12", "HEAD"});
  g.manifest.base = head ? *head : std::string();
  return g;
}

// The member a ticket was delegated to ("" = none): the last delegate line of its trail.
std::string delegated_to(const core::Ticket& t) {
  std::string who;
  for (const auto& e : t.trail) {
    if (e.type == core::TrailEntry::Type::Level && e.role == "delegate") who = e.get("to");
  }
  return who;
}

// The tickets delegated to the member, the remarks and requests about their blocks, the project's pins and
// .gitignore go with the workspace.
std::vector<std::string> messages_for(const fs::path& root, const core::Workspace& w) {
  std::vector<std::string> out;
  core::TicketStore store(root);
  if (auto ts = store.list()) {
    for (const auto& t : *ts) {
      if (delegated_to(t) == w.member) out.push_back(core::rel_str(root, store.file(t.id)));
    }
  }
  if (auto rs = core::load_remarks(root)) {
    for (const auto& r : *rs) {
      if (w.owns(r.block)) out.push_back(".karkas/remarks/" + r.id + ".ksl");
    }
  }
  if (auto qs = core::load_requests(root)) {
    for (const auto& q : *qs) {
      if (w.owns(q.to) || w.owns(q.from)) out.push_back(".karkas/requests/" + q.id + ".ksl");
    }
  }
  std::error_code ec;
  for (const char* f : {"pins.ksl", ".gitignore"}) {
    if (fs::exists(root / f, ec)) out.emplace_back(f);
  }
  return out;
}

std::string json_list(const std::vector<std::string>& v) {
  std::string out = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    std::string s;
    for (char c : v[i]) s += (c == '"' || c == '\\') ? std::string("\\") + c : std::string(1, c);
    out += (i ? ", \"" : "\"") + s + "\"";
  }
  return out + "]";
}

}  // namespace

kk::Result<ExportResult> export_workspace(const fs::path& root, const std::string& member, const fs::path& dest) {
  std::error_code ec;
  if (fs::exists(dest, ec) && !fs::is_empty(dest, ec)) {
    return kk::fail("team", dest.string() + " is not empty (karkas team update refreshes a workspace)");
  }
  auto given = given_to(root, member);
  if (!given) return std::unexpected(given.error());
  ExportResult out;
  out.manifest = given->manifest;
  for (const auto& [b, p] : given->parts) {
    for (const auto& w : p.write) {
      for (const auto& f : files_in(root, w)) out.own_files += copy_into(root, dest, f) ? 1 : 0;
    }
    for (const auto& f : p.read) out.read_files += copy_into(root, dest, f) ? 1 : 0;
  }
  for (const auto& f : messages_for(root, given->manifest)) out.read_files += copy_into(root, dest, f) ? 1 : 0;
  if (auto r = index::ensure_karkas_dir(dest); !r) return std::unexpected(r.error());  // with its .gitignore of derived data
  if (auto r = core::write_file(core::workspace_file(dest), core::write_workspace(given->manifest)); !r) return std::unexpected(r.error());
  // A repository of its own: the member's commits since karkas-base are what comes back.
  for (const auto& args : std::vector<std::vector<std::string>>{
           {"init", "--quiet"},
           {"add", "-A"},
           {"-c", "user.name=karkas", "-c", "user.email=karkas@localhost", "commit", "--quiet", "-m",
            fmt::format("karkas workspace of {} from {}", member, given->manifest.base.empty() ? "?" : given->manifest.base)},
           {"tag", "karkas-base"}}) {
    if (auto r = git(dest, args); !r) return kk::fail("git", "in the workspace: " + r.error().message);
  }
  return out;
}

kk::Result<std::size_t> update_workspace(const fs::path& root, const std::string& member, const fs::path& dest) {
  auto ws = core::load_workspace(dest);
  if (!ws || !ws->has_value() || (*ws)->member != member) return kk::fail("team", dest.string() + " is not the workspace of " + member);
  auto given = given_to(root, member);
  if (!given) return std::unexpected(given.error());
  std::size_t n = 0;
  for (const auto& [b, p] : given->parts) {
    for (const auto& f : p.read) n += copy_into(root, dest, f) ? 1 : 0;
    for (const auto& fr : p.frozen) {
      for (const auto& f : files_in(root, fr)) n += copy_into(root, dest, f) ? 1 : 0;
    }
  }
  for (const auto& f : messages_for(root, given->manifest)) n += copy_into(root, dest, f) ? 1 : 0;
  if (auto r = core::write_file(core::workspace_file(dest), core::write_workspace(given->manifest)); !r) return std::unexpected(r.error());
  return n;
}

kk::Result<std::pair<fs::path, int>> submit_workspace(const fs::path& ws_root, const fs::path& file) {
  auto ws = core::load_workspace(ws_root);
  if (!ws || !ws->has_value()) return kk::fail("team", "not a workspace: karkas team submit runs in a member's workspace");
  auto ahead = git(ws_root, {"rev-list", "--count", "karkas-base..HEAD"});
  if (!ahead) return std::unexpected(ahead.error());
  const int commits = std::atoi(ahead->c_str());
  if (commits == 0) return kk::fail("team", "nothing to submit: commit your work first");
  const fs::path out = file.empty() ? ws_root.parent_path() / fmt::format("{}-{}.kkbundle", (*ws)->member, core::today_date()) : fs::absolute(file);
  if (auto r = git(ws_root, {"bundle", "create", out.string(), "--all"}); !r) return std::unexpected(r.error());
  return std::pair{out, commits};
}

kk::Result<Verdict> verify_bundle(const fs::path& root, const fs::path& bundle, const fs::path& scratch) {
  Verdict v;
  v.clone = scratch / "member";
  if (auto r = git(scratch, {"clone", "--quiet", fs::absolute(bundle).string(), v.clone.string()}); !r) {
    return kk::fail("team", "not a karkas bundle: " + r.error().message);
  }
  auto manifest = core::load_workspace(v.clone);
  if (!manifest || !manifest->has_value()) return kk::fail("team", "the bundle holds no workspace (.karkas/workspace.ksl)");
  v.member = (*manifest)->member;
  v.base = (*manifest)->base;
  v.head = git(v.clone, {"rev-parse", "--short=12", "HEAD"}).value_or("");
  auto diff = git(v.clone, {"diff", "--name-status", "--no-renames", "karkas-base", "HEAD"});
  if (!diff) return kk::fail("team", "the bundle has no karkas-base tag: " + diff.error().message);
  for (const auto& line : core::split(*diff, '\n')) {
    auto tab = line.find('\t');
    if (tab == std::string::npos || line.empty()) continue;
    // The manifest is the organizer's to write; a member's own team.ksl (nested delegation, docs/adr/0069) is
    // their business and never changes the organizer's.
    if (line.substr(tab + 1) == ".karkas/workspace.ksl" || line.substr(tab + 1) == "team.ksl") continue;
    v.changed.emplace_back(line[0], line.substr(tab + 1));
  }
  // What the member may change, by the project as it is now.
  auto schema = core::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  auto team = team_of(root);
  if (!team) return std::unexpected(team.error());
  std::vector<core::Projection> mine;
  std::vector<core::Boundary> bounds;
  for (const auto& a : assignments_of(*team, v.member)) {
    bounds.push_back(core::boundary_of(*schema, a.block));
    mine.push_back(core::projection_of(*schema, bounds.back()));
  }
  if (mine.empty()) v.violations.push_back(fmt::format("{} has no blocks in team.ksl", v.member));
  core::Workspace owner;  // the member's blocks, to judge their messages
  owner.member = v.member;
  for (const auto& b : bounds) owner.own.push_back(b.root);
  // A ticket delegated to the member, a remark on their blocks, a request to or from them: theirs to answer.
  auto message_allowed = [&](char op, const std::string& path) {
    if (op == 'D') return false;
    const auto id = fs::path(path).stem().string();
    if (path.starts_with(".karkas/remarks/")) {
      auto r = core::load_remark(v.clone, id);
      return r && owner.owns(r->block);
    }
    if (path.starts_with(".karkas/requests/")) {
      auto q = core::load_request(v.clone, id);
      return q && (owner.owns(q->to) || owner.owns(q->from));
    }
    if (path.starts_with(".karkas/tickets/")) {
      auto t = core::TicketStore(v.clone).load(id);
      auto was = core::TicketStore(root).load(id);  // delegated by the organizer, not by the member
      return t && was && delegated_to(*was) == v.member;
    }
    return false;
  };
  std::set<std::string> secrets;
  for (const auto& [op, path] : v.changed) {
    const bool allowed = std::any_of(mine.begin(), mine.end(), [&](const core::Projection& p) { return core::may_write(p, path); }) ||
                         message_allowed(op, path);
    if (!allowed) {
      const bool frozen = std::any_of(mine.begin(), mine.end(), [&](const core::Projection& p) {
        return std::any_of(p.frozen.begin(), p.frozen.end(), [&](const std::string& f) { return path == f || path.starts_with(f + "/"); });
      });
      v.violations.push_back(frozen ? "frozen (the boundary): " + path : "outside the member's blocks: " + path);
    }
    if (op == 'D') continue;
    for (const auto& l : core::split(core::read_file(v.clone / path).value_or(""), '\n')) {
      for (const auto& w : core::split_ws(l)) {
        if (core::looks_like_secret(w)) secrets.insert("looks like a key: " + path);
      }
    }
  }
  v.warnings.assign(secrets.begin(), secrets.end());
  if (!v.base.empty()) {
    auto now = git(root, {"rev-parse", "--short=12", "HEAD"});
    if (now && *now != v.base) v.warnings.push_back(fmt::format("the project moved on since the workspace was made ({} -> {}): karkas team update", v.base, *now));
  }
  // The project with the change: its checks and boundaries, in a worktree of its own.
  const fs::path tree = scratch / "project";
  if (auto r = git(root, {"worktree", "add", "--quiet", "--detach", tree.string(), "HEAD"}); !r) {
    v.warnings.push_back("not checked against the project (not a git repository with a commit): " + r.error().message);
    return v;
  }
  for (const auto& [op, path] : v.changed) {
    std::error_code ec;
    if (op == 'D') {
      fs::remove(tree / path, ec);
    } else {
      copy_into(v.clone, tree, path);
    }
  }
  if (auto s = core::load_schema(tree)) {
    // In a workspace (a member who gives work on) only their own blocks count.
    for (const auto& i : core::workspace_issues(tree, *s, core::check_schema(*s))) v.errors += i.severity == 'E' ? 1 : 0;
    for (const auto& b : bounds) {
      if (core::boundary_hash(*s, b.exported) != b.hash) {
        v.violations.push_back(fmt::format("the boundary of {} changed: a change of its ports, inv or api needs an approved @change first", b.root));
      }
    }
  } else {
    v.errors += 1;
  }
  (void)git(root, {"worktree", "remove", "--force", tree.string()});
  return v;
}

kk::Result<std::string> accept_bundle(const fs::path& root, const Verdict& v, const fs::path& scratch) {
  if (!v.ok()) return kk::fail("team", "the bundle did not pass karkas team verify");
  auto parent = git(root, {"rev-parse", "--verify", "-q", "refs/heads/integration"});
  if (!parent) parent = git(root, {"rev-parse", "HEAD"});
  if (!parent) return std::unexpected(parent.error());
  // An index of its own: the organizer's index and files stay as they are.
  const std::map<std::string, std::string> env{{"GIT_INDEX_FILE", (scratch / "integration.index").string()}};
  if (auto r = git(root, {"read-tree", *parent}, env); !r) return std::unexpected(r.error());
  for (const auto& [op, path] : v.changed) {
    if (op == 'D') {
      if (auto r = git(root, {"update-index", "--force-remove", path}, env); !r) return std::unexpected(r.error());
      continue;
    }
    auto sha = git(root, {"hash-object", "-w", (v.clone / path).string()});
    if (!sha) return std::unexpected(sha.error());
    std::error_code ec;
    const bool exec = (fs::status(v.clone / path, ec).permissions() & fs::perms::owner_exec) != fs::perms::none;
    if (auto r = git(root, {"update-index", "--add", "--cacheinfo", fmt::format("{},{},{}", exec ? "100755" : "100644", *sha, path)}, env); !r) {
      return std::unexpected(r.error());
    }
  }
  auto tree = git(root, {"write-tree"}, env);
  if (!tree) return std::unexpected(tree.error());
  auto who = core::split(git(v.clone, {"log", "-1", "--format=%an%n%ae"}).value_or(""), '\n');
  // The member is the author, the organizer (their git identity, or karkas without one) the committer.
  const std::map<std::string, std::string> ids{{"GIT_AUTHOR_NAME", who.empty() ? "karkas" : who[0]},
                                               {"GIT_AUTHOR_EMAIL", who.size() > 1 ? who[1] : "karkas@localhost"},
                                               {"GIT_COMMITTER_NAME", git(root, {"config", "user.name"}).value_or("karkas")},
                                               {"GIT_COMMITTER_EMAIL", git(root, {"config", "user.email"}).value_or("karkas@localhost")}};
  auto commit = git(root, {"commit-tree", *tree, "-p", *parent, "-m", fmt::format("team: work of {} ({} files, karkas team accept)", v.member, v.changed.size())}, ids);
  if (!commit) return std::unexpected(commit.error());
  if (auto r = git(root, {"update-ref", "refs/heads/integration", *commit}); !r) return std::unexpected(r.error());
  return *commit;
}

std::string verdict_text(const Verdict& v) {
  std::string out = fmt::format("{} ({} -> {}): {} files changed\n", v.member, v.base, v.head, v.changed.size());
  for (const auto& [op, path] : v.changed) out += fmt::format("  {} {}\n", op, path);
  for (const auto& w : v.violations) out += "refused: " + w + "\n";
  if (v.errors > 0) out += fmt::format("refused: karkas check finds {} errors in the project with this change\n", v.errors);
  for (const auto& w : v.warnings) out += "warning: " + w + "\n";
  out += v.ok() ? "ok: karkas team accept takes it into the branch integration\n" : "not accepted\n";
  return out;
}

std::string verdict_json(const Verdict& v) {
  std::vector<std::string> changed;
  for (const auto& [op, path] : v.changed) changed.push_back(std::string(1, op) + " " + path);
  return fmt::format("{{\"ok\": {}, \"member\": \"{}\", \"base\": \"{}\", \"head\": \"{}\", \"errors\": {}, \"changed\": {}, \"violations\": {}, \"warnings\": {}}}\n",
                     v.ok() ? "true" : "false", v.member, v.base, v.head, v.errors, json_list(changed), json_list(v.violations), json_list(v.warnings));
}

}  // namespace kk::code
