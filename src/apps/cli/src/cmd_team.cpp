// karkas team (docs/adr/0065): team mode through git, without a server. The organizer assigns subtrees,
// exports a workspace per member (the subtree, and read-only the cards and api of its neighbours), and
// takes the member's work back as a git bundle: verified (only the member's files, frozen boundary, checks)
// and committed to the branch `integration`, never into the organizer's working tree.
#include <fmt/format.h>

#include <chrono>
#include <iostream>
#include <map>
#include <set>

#include "app.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/team.hpp"
#include "kk/project/remarks.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/team.hpp"

namespace kk::cli {
namespace {

namespace fs = std::filesystem;

Result<std::string> git(const fs::path& dir, std::vector<std::string> args, std::map<std::string, std::string> env = {}) {
  std::vector<std::string> argv = {"git", "-C", dir.string()};
  argv.insert(argv.end(), args.begin(), args.end());
  base::RunOptions o;
  o.argv = std::move(argv);
  o.errors_apart = true;  // what git says to its user is no part of the answer
  o.cwd = dir;
  o.timeout = std::chrono::seconds(300);
  // The user's own git, in the user's environment: GIT_AUTHOR_* must reach it (a clean environment drops
  // names that look like secrets, "auth" among them).
  o.clean_env = false;
  o.env = std::move(env);
  auto r = base::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return kk::fail("git", std::string(base::trim(r->complaint())));
  return std::string(base::trim(r->output));
}

project::Schema schema_of(const fs::path& root) {
  auto s = project::load_schema(root);
  if (!s) die(s.error().str());
  return std::move(*s);
}

project::Team team_of(const fs::path& root) {
  auto t = project::load_team(root);
  if (!t) die(t.error().str());
  if (!t->has_value()) die("no team.ksl: karkas team init");
  return std::move(**t);
}

std::vector<project::Assignment> assignments_of(const project::Team& t, const std::string& member) {
  std::vector<project::Assignment> out;
  for (const auto& a : t.assignments) {
    if (a.member == member) out.push_back(a);
  }
  return out;
}

// A scratch folder removed at the end of the command.
struct Scratch {
  fs::path dir;
  Scratch() {
    dir = fs::temp_directory_path() / fmt::format("karkas-team-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    fs::create_directories(dir);
  }
  ~Scratch() {
    base::remove_tree(dir);
  }
  Scratch(const Scratch&) = delete;
  Scratch& operator=(const Scratch&) = delete;
};

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("team", "team mode through git: assign subtrees, export workspaces, take the work back (ADR 0065)");
  cmd->require_subcommand(1);
  static std::string name, block, member, to, bundle;
  static bool observer = false, json = false;

  auto* init = cmd->add_subcommand("init", "start team.ksl (you are the organizer)");
  init->add_option("--organizer", name, "your name (default: me)");
  init->callback([&app] {
    if (auto t = project::load_team(app.root()); t && t->has_value()) die("team.ksl exists already");
    auto schema = schema_of(app.root());
    project::Team t;
    t.project = schema.project.name.empty() ? app.root().filename().string() : schema.project.name;
    t.organizer = name.empty() ? "me" : name;
    if (auto r = project::save_team(app.root(), t); !r) die(r.error().str());
    std::cout << "team.ksl: organizer " << t.organizer << " (add members: karkas team member <name>)\n";
  });

  auto* add_member = cmd->add_subcommand("member", "add a member (an owner, or --observer)");
  add_member->add_option("name", name, "the member's name")->required();
  add_member->add_flag("--observer", observer, "sees the blocks given, changes nothing");
  add_member->callback([&app] {
    auto t = team_of(app.root());
    if (t.member(name) != nullptr) die(name + " is a member already");
    t.members.push_back({name, observer ? "observer" : "owner"});
    if (auto r = project::save_team(app.root(), t); !r) die(r.error().str());
    std::cout << name << ": " << (observer ? "observer" : "owner") << "\n";
  });

  auto* assign = cmd->add_subcommand("assign", "give a block and everything under it to a member");
  assign->add_option("block", block, "a leaf or a group")->required();
  assign->add_option("member", member, "the member")->required();
  assign->callback([&app] {
    if (auto why = project::nested_assign_problem(app.root(), block); !why.empty()) die(why);
    auto schema = schema_of(app.root());
    auto t = team_of(app.root());
    if (auto r = project::assign_block(t, schema, block, member); !r) die(r.error().message);
    if (auto r = project::save_team(app.root(), t); !r) die(r.error().str());
    auto b = project::boundary_of(schema, block);
    std::cout << fmt::format("{} -> {}: {} blocks, exported {}, relies on {}\n", block, member, b.own.size(),
                             b.exported.empty() ? "nothing" : base::join(b.exported, ", "), b.foreign.empty() ? "nothing" : base::join(b.foreign, ", "));
  });

  auto* unassign = cmd->add_subcommand("unassign", "take a block back (the organizer owns it again)");
  unassign->add_option("block", block, "the assigned block")->required();
  unassign->callback([&app] {
    auto t = team_of(app.root());
    const auto n = t.assignments.size();
    std::erase_if(t.assignments, [](const project::Assignment& a) { return a.block == block; });
    if (t.assignments.size() == n) die(block + " is not assigned");
    if (auto r = project::save_team(app.root(), t); !r) die(r.error().str());
    std::cout << block << ": the organizer's again\n";
  });

  auto* list = cmd->add_subcommand("list", "members, assignments and their boundaries");
  list->callback([&app] {
    auto schema = schema_of(app.root());
    auto t = team_of(app.root());
    std::cout << "organizer " << t.organizer << "\n";
    for (const auto& m : t.members) {
      std::cout << "member " << m.name << (m.role == "owner" ? "" : " (observer)") << "\n";
      for (const auto& a : assignments_of(t, m.name)) {
        auto b = project::boundary_of(schema, a.block);
        std::cout << fmt::format("  {}  since {}  boundary {}  exported {}\n", a.block, a.since, b.hash,
                                 b.exported.empty() ? "-" : base::join(b.exported, ", "));
      }
    }
    for (const auto& i : project::check_team(t, schema)) std::cout << i.code << " " << i.message << "\n";
  });

  auto* paths = cmd->add_subcommand("paths", "what a member gets for a block: written, frozen and read-only files");
  paths->add_option("block", block, "an assigned (or any) block")->required();
  paths->add_flag("--json", json, "as JSON (for a server)");
  paths->callback([&app] {
    auto schema = schema_of(app.root());
    if (schema.find(block) == nullptr) die("no block " + block);
    auto b = project::boundary_of(schema, block);
    auto p = project::projection_of(schema, b);
    if (json) {
      std::cout << project::projection_json(b, p);
      return;
    }
    std::cout << fmt::format("boundary {} of {}: exported {}; relies on {}\n", b.hash, block, b.exported.empty() ? "-" : base::join(b.exported, ", "),
                             b.foreign.empty() ? "-" : base::join(b.foreign, ", "));
    for (const auto& w : p.write) std::cout << "write   " << w << "/\n";
    for (const auto& f : p.frozen) std::cout << "frozen  " << f << "/\n";
    for (const auto& r : p.read) std::cout << "read    " << r << "\n";
  });

  auto* exp = cmd->add_subcommand("export", "make a member's workspace: their blocks and, read-only, what they rely on");
  exp->add_option("member", member, "the member")->required();
  exp->add_option("--to", to, "a new folder for the workspace")->required();
  exp->callback([&app] {
    auto r = edit::export_workspace(app.root(), member, fs::absolute(to));
    if (!r) die(r.error().str());
    std::cout << fmt::format("workspace of {} in {}: {} files of their blocks, {} read-only\n", member, fs::absolute(to).string(), r->own_files,
                             r->read_files);
    for (const auto& [root_block, hash] : r->manifest.boundary) std::cout << fmt::format("  {}: boundary {}\n", root_block, hash);
    std::cout << "they work and commit there, then: karkas team submit (a .kkbundle file back to you)\n";
  });

  auto* update = cmd->add_subcommand("update", "refresh a member's workspace: the neighbours' cards and api, frozen files, messages");
  update->add_option("member", member, "the member")->required();
  update->add_option("--to", to, "the member's workspace folder")->required();
  update->callback([&app] {
    auto n = edit::update_workspace(app.root(), member, fs::absolute(to));
    if (!n) die(n.error().str());
    std::cout << fmt::format("{} files refreshed in {}; the member commits them: git add -A && git commit -m \"karkas update\"\n", *n,
                             fs::absolute(to).string());
  });

  auto* status = cmd->add_subcommand("status", "in a workspace: my blocks, their boundary, requests and remarks");
  status->callback([&app] {
    auto ws = project::load_workspace(app.root());
    if (!ws) die(ws.error().str());
    if (!ws->has_value()) {
      auto t = project::load_team(app.root());
      if (!t || !t->has_value()) die("neither a workspace nor a project with team.ksl");
      std::cout << "the organizer's project: karkas team list\n";
      return;
    }
    const auto& w = **ws;
    std::cout << fmt::format("workspace of {} ({}), from {}\n", w.member, w.project, w.base.empty() ? "?" : w.base);
    auto schema = project::load_schema(app.root());
    for (const auto& [root_block, hash] : w.boundary) {
      std::vector<std::string> exported;
      for (const auto& [r, ids] : w.exported) {
        if (r == root_block) exported = ids;
      }
      std::string now = "?";
      if (schema) now = project::boundary_hash(*schema, exported);
      std::cout << fmt::format("  {}: boundary {}{}\n", root_block, hash, now == hash ? " (unchanged)" : " -> " + now + " CHANGED: needs an approved @change");
      if (schema) {
        for (const auto& id : exported) {
          if (const auto* blk = schema->find(id)) {
            for (const auto& inv : blk->invs) std::cout << "    promise " << id << ": " << inv.text << "\n";
          }
        }
      }
    }
    if (auto qs = project::load_requests(app.root())) {
      for (const auto& q : *qs) {
        if (q.status == "pending") std::cout << fmt::format("  request {} from {}: {}\n", q.id, q.from, q.text);
      }
    }
    if (auto rs = project::load_remarks(app.root())) {
      for (const auto& r : *rs) {
        if (r.status == "open") std::cout << fmt::format("  remark {} on {}: {}\n", r.id, r.block, r.text);
      }
    }
    auto dirty = git(app.root(), {"status", "--porcelain"});
    auto ahead = git(app.root(), {"rev-list", "--count", "karkas-base..HEAD"});
    std::cout << fmt::format("  {} commits to submit{}\n", ahead ? *ahead : std::string("?"), dirty && !dirty->empty() ? ", and changes not committed yet" : "");
  });

  auto* submit = cmd->add_subcommand("submit", "in a workspace: pack my commits for the organizer (a .kkbundle file)");
  submit->add_option("--to", to, "the file (default: next to the workspace)");
  submit->callback([&app] {
    if (auto dirty = git(app.root(), {"status", "--porcelain"}); dirty && !dirty->empty()) {
      std::cerr << "karkas: changes not committed are not in the bundle\n";
    }
    auto r = edit::submit_workspace(app.root(), to.empty() ? fs::path() : fs::path(to));
    if (!r) die(r.error().str());
    std::cout << fmt::format("{}: {} commits; send it to the organizer (karkas team verify / accept)\n", r->first.string(), r->second);
  });

  auto* verify = cmd->add_subcommand("verify", "check a member's bundle without taking it");
  verify->add_option("bundle", bundle, "the .kkbundle file")->required();
  verify->add_flag("--json", json, "as JSON (for a server)");
  verify->callback([&app] {
    Scratch scratch;
    auto v = edit::verify_bundle(app.root(), bundle, scratch.dir);
    if (!v) die(v.error().str());
    std::cout << (json ? edit::verdict_json(*v) : edit::verdict_text(*v));
    if (!v->ok()) throw CLI::RuntimeError(2);
  });

  auto* accept = cmd->add_subcommand("accept", "check a member's bundle and commit it to the branch integration");
  accept->add_option("bundle", bundle, "the .kkbundle file")->required();
  accept->callback([&app] {
    Scratch scratch;
    auto v = edit::verify_bundle(app.root(), bundle, scratch.dir);
    if (!v) die(v.error().str());
    std::cout << edit::verdict_text(*v);
    if (!v->ok()) throw CLI::RuntimeError(2);
    auto commit = edit::accept_bundle(app.root(), *v, scratch.dir);
    if (!commit) die(commit.error().str());
    std::cout << fmt::format("integration <- {}: run the full tests, then merge it (git merge integration)\n", commit->substr(0, 12));
  });
});

}  // namespace
}  // namespace kk::cli
