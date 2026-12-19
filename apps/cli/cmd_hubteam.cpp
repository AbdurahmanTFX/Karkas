// karkas hub (docs/adr/0066): team projects on Karkas Hub. The organizer publishes the project (its git
// repository goes to the Hub), invites people and assigns blocks; each member works in their own workspace
// repository (karkas team export, made by the Hub) and pushes; the Hub verifies and takes good work into the
// organizer's branch integration. Git reaches the Hub with the login's token through `karkas hub
// git-credential`, so no token is written into a repository.
#include <fmt/format.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "app.hpp"
#include "kk/core/config.hpp"
#include "kk/core/json_text.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/http.hpp"
#include "kk/llm/hub.hpp"
#include "kk/runner/process.hpp"

namespace kk::cli {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::string hub_of(const std::string& opt) {
  if (!opt.empty()) return opt;
  if (const char* h = std::getenv("KARKAS_HUB"); h != nullptr && *h != '\0') return h;
  auto cfg = core::load_config(fs::current_path());
  if (cfg && !cfg->hub_url.empty()) return cfg->hub_url;
  auto creds = llm::load_credentials();
  return creds ? creds->hub : std::string();
}

json call(const std::string& hub, const std::string& method, const std::string& path, const json& body = nullptr) {
  const auto http = llm::web_transport();
  auto r = llm::hub_api(*http, hub, method, path, body.is_null() ? std::string() : body.dump(), llm::hub_token());
  if (!r) die(r.error().message);
  if (r->empty()) return json::object();
  auto j = json::parse(*r, nullptr, false);
  if (j.is_discarded()) die("the Hub's answer is not JSON");
  return j;
}

// git in dir, with the user's environment; dies with git's words on failure.
std::string git(const fs::path& dir, std::vector<std::string> args) {
  std::vector<std::string> argv = {"git", "-C", dir.string()};
  argv.insert(argv.end(), args.begin(), args.end());
  runner::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = dir;
  o.clean_env = false;
  o.timeout = std::chrono::minutes(30);
  auto r = runner::run(o);
  if (!r) die(r.error().message);
  if (!r->ok()) die("git: " + std::string(core::trim(r->output)));
  return std::string(core::trim(r->output));
}

// The credential helper git calls for the Hub's address (per repository: nothing global changes).
std::string helper() { return fmt::format("!'{}' hub git-credential", core::self_executable().string()); }

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("hub", "team projects on Karkas Hub: publish, invite, assign, open, submissions (ADR 0066)");
  cmd->require_subcommand(1);
  static std::string hub, name, project, email, code, block, member, to, remote = "hub", op;
  static bool observer = false;
  cmd->add_option("--hub", hub, "the Hub's address (default: [hub] url, or the one you logged in to)");

  auto* projects = cmd->add_subcommand("projects", "your projects: the ones you organize and the ones you are a member of");
  projects->callback([] {
    auto j = call(hub_of(hub), "GET", "/v1/projects");
    if (j["projects"].empty()) std::cout << "no projects yet: karkas hub publish, or karkas hub join <code>\n";
    for (const auto& p : j["projects"]) {
      std::string blocks;
      if (p.contains("blocks") && p["blocks"].is_array()) {
        for (const auto& b : p["blocks"]) blocks += (blocks.empty() ? "" : ", ") + b.get<std::string>();
      }
      std::cout << fmt::format("{}  {}{}{}\n", core::json_str(p, "name"), core::json_str(p, "role"), blocks.empty() ? "" : "  blocks " + blocks,
                               core::json_str(p, "git").empty() ? "" : "  " + core::json_str(p, "git"));
    }
  });

  auto* publish = cmd->add_subcommand("publish", "put this project on the Hub (you organize it); its git repository goes there");
  publish->add_option("--name", name, "the project's name on the Hub (a-z, 0-9, '-'; default: the folder's name)");
  publish->add_option("--remote", remote, "the git remote to add (default: hub)");
  publish->callback([&app] {
    const fs::path root = app.root();
    git(root, {"rev-parse", "--verify", "HEAD"});  // a repository with a commit
    std::string n = name.empty() ? core::to_lower(root.filename().string()) : name;
    auto j = call(hub_of(hub), "POST", "/v1/projects", json{{"name", n}});
    const auto url = core::json_str(j, "git");
    git(root, {"config", "credential." + hub_of(hub) + ".helper", helper()});
    if (git(root, {"remote"}).find(remote) != std::string::npos) {
      git(root, {"remote", "set-url", remote, url});
    } else {
      git(root, {"remote", "add", remote, url});
    }
    git(root, {"push", "--quiet", remote, "HEAD:main"});
    std::cout << fmt::format("{} is on the Hub ({}); invite people: karkas hub invite {} <email>\n", n, url, n);
  });

  auto* invite = cmd->add_subcommand("invite", "invite someone by address (they join with the code)");
  invite->add_option("project", project, "the project")->required();
  invite->add_option("email", email, "their address")->required();
  invite->add_flag("--observer", observer, "sees the blocks given, changes nothing");
  invite->callback([] {
    auto j = call(hub_of(hub), "POST", "/v1/projects/" + project + "/invites", json{{"email", email}, {"role", observer ? "observer" : "owner"}});
    std::cout << fmt::format("send them: {} (valid {} days)\n", core::json_str(j, "join"), j.value("expires_s", 0) / 86400);
  });

  auto* join = cmd->add_subcommand("join", "accept an invitation");
  join->add_option("code", code, "the code from the invitation")->required();
  join->callback([] {
    auto j = call(hub_of(hub), "POST", "/v1/invites/" + code + "/accept");
    std::cout << fmt::format("you are {} in {}; once the organizer assigns you blocks: karkas hub open {}\n", core::json_str(j, "member"), core::json_str(j, "project"),
                             core::json_str(j, "project"));
  });

  auto* members = cmd->add_subcommand("members", "the members of a project and their blocks");
  members->add_option("project", project, "the project")->required();
  members->callback([] {
    auto j = call(hub_of(hub), "GET", "/v1/projects/" + project + "/members");
    for (const auto& m : j["members"]) {
      std::string blocks;
      for (const auto& b : m["blocks"]) blocks += (blocks.empty() ? "" : ", ") + b.get<std::string>();
      std::cout << fmt::format("{}  {}{}{}\n", core::json_str(m, "name"), core::json_str(m, "role"), core::json_str(m, "email").empty() ? "" : "  " + core::json_str(m, "email"),
                               blocks.empty() ? "" : "  blocks " + blocks);
    }
  });

  auto* assign = cmd->add_subcommand("assign", "give a block and everything under it to a member (the Hub makes their workspace)");
  assign->add_option("project", project, "the project")->required();
  assign->add_option("block", block, "a leaf or a group")->required();
  assign->add_option("member", member, "the member's name (karkas hub members)")->required();
  assign->callback([] {
    auto j = call(hub_of(hub), "PUT", "/v1/projects/" + project + "/assignments/" + block, json{{"member", member}});
    std::cout << fmt::format("{} -> {}; their workspace: {}\n", block, member, core::json_str(j, "git"));
  });

  auto* unassign = cmd->add_subcommand("unassign", "take a block back");
  unassign->add_option("project", project, "the project")->required();
  unassign->add_option("block", block, "the block")->required();
  unassign->callback([] {
    call(hub_of(hub), "DELETE", "/v1/projects/" + project + "/assignments/" + block);
    std::cout << block << ": the organizer's again\n";
  });

  auto* open = cmd->add_subcommand("open", "clone your workspace of a project (or the whole project, as its organizer)");
  open->add_option("project", project, "the project")->required();
  open->add_option("--to", to, "the folder (default: the project's name)");
  open->callback([] {
    const auto h = hub_of(hub);
    auto j = call(h, "GET", "/v1/projects");
    std::string url;
    for (const auto& p : j["projects"]) {
      if (core::json_str(p, "name") == project) url = core::json_str(p, "git");
    }
    if (url.empty()) die(fmt::format("{}: not one of your projects, or your workspace is not ready (the organizer assigns blocks)", project));
    const fs::path dest = fs::absolute(to.empty() ? project : to);
    git(fs::current_path(), {"-c", "credential." + h + ".helper=" + helper(), "clone", "--quiet", url, dest.string()});
    git(dest, {"config", "credential." + h + ".helper", helper()});
    std::cout << fmt::format("{}: work, commit and git push; the Hub checks each push (karkas hub submissions {})\n", dest.string(), project);
  });

  auto* subs = cmd->add_subcommand("submissions", "what the Hub did with the pushes of members");
  subs->add_option("project", project, "the project")->required();
  subs->callback([] {
    auto j = call(hub_of(hub), "GET", "/v1/projects/" + project + "/submissions");
    if (j["submissions"].empty()) std::cout << "no submissions yet\n";
    for (const auto& s : j["submissions"]) {
      std::cout << fmt::format("{}  {}  {}  {}{}\n", core::json_str(s, "time"), core::json_str(s, "member"), core::json_str(s, "status"), core::json_str(s, "head"),
                               core::json_str(s, "commit").empty() ? "" : " -> integration " + core::json_str(s, "commit"));
      if (s.contains("verdict") && s["verdict"].contains("violations")) {
        for (const auto& v : s["verdict"]["violations"]) std::cout << "    " << v.get<std::string>() << "\n";
      }
      if (!core::json_str(s, "error").empty()) std::cout << "    " << core::json_str(s, "error") << "\n";
    }
  });

  // git's credential helper: `get` reads the request on stdin and answers with the token for the Hub's host.
  auto* cred = cmd->add_subcommand("git-credential", "git's credential helper for the Hub (set by publish and open)");
  cred->add_option("op", op, "get | store | erase")->required();
  cred->callback([] {
    if (op != "get") return;  // store and erase: the login stays in karkas's own file
    std::string request((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
    std::cout << llm::git_credential_answer(request, hub_of(hub), llm::hub_token());
  });
});

}  // namespace
}  // namespace kk::cli
