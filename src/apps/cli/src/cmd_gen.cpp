// karkas init <dir> and karkas gen cmake|mocks|probe|skel (8.3, 13.1).
#include <fmt/format.h>

#include <algorithm>
#include <iostream>
#include <regex>

#include "app.hpp"
#include "kk/base/error.hpp"
#include "kk/base/generated.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/gen.hpp"
#include "kk/edit/init.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/discover.hpp"
#include "kk/project/config.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/schema.hpp"

namespace kk::cli {
namespace {

void report(const Result<base::GenResult>& r) {
  if (!r) die(r.error().str());
  for (const auto& f : r->written) std::cout << "wrote " << f << "\n";
  for (const auto& f : r->skipped) std::cout << "kept  " << f << " (yours)\n";
  for (const auto& f : r->removed) std::cout << "removed " << f << "\n";
  for (const auto& p : r->problems) std::cout << "not renewed: " << p << "\n";
  if (r->problems.empty() && r->written.empty() && r->skipped.empty() && r->removed.empty()) std::cout << "up to date\n";
}

AutoRegister reg_gen([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("gen", "deterministic generation: cmake | mocks | probe | skel | guide | agents | ci");
  static std::string what;
  static std::string block = "all";
  static std::string version;
  static bool force = false;
  cmd->add_option("what", what, "cmake | mocks | probe | skel | all | guide (Karkas block of AGENTS.md / CLAUDE.md) | agents (Claude Code subagents: of the roles, in modes api and mcp of the model tiers) | ci (a GitHub workflow with karkas check)")
      ->required()
      ->check(CLI::IsMember({"cmake", "mocks", "probe", "skel", "all", "guide", "agents", "ci"}));
  cmd->add_option("block", block, "block for mocks/skel (default: all)");
  cmd->add_option("--version", version, "ci: the karkas release the workflow installs (default: this karkas)");
  cmd->add_flag("--force", force, "ci: write the workflow again over an existing one");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto load = [&] {
      auto s = project::load_schema(root);
      if (!s) die(s.error().str());
      return *s;
    };
    if (what == "probe" || what == "all") report(edit::write_probe(load()));
    if (what == "skel" || what == "all") report(edit::write_skel(load(), block));
    if (what == "mocks" || what == "all") report(edit::write_mocks(load(), block));
    if (what == "cmake" || what == "all") report(edit::write_cmake(load()));
    if (what == "guide") {
      auto g = edit::write_agent_guide(root, "AGENTS.md");
      if (!g) die(g.error().str());
      std::cout << "AGENTS.md: " << *g << "\n";
      auto claude_bin = base::find_in_path("claude");
      bool has_claude = (claude_bin != "claude" && base::is_executable(claude_bin)) || fs::exists(root / "CLAUDE.md");
      if (has_claude) {
        auto cg = edit::write_agent_guide(root, "CLAUDE.md");
        if (!cg) die(cg.error().str());
        std::cout << "CLAUDE.md: " << *cg << "\n";
      }
      // The pins of every block next to its code (docs/adr/0059).
      report(edit::write_block_guides(load()));
    }
    if (what == "ci") {
      auto r = edit::write_ci(root, version.empty() ? std::string(KARKAS_VERSION) : version, force);
      if (!r) die(r.error().str());
      std::cout << *r << "\n";
    }
    if (what == "agents") {
      auto cfg = project::load_config(root);
      if (!cfg) die(cfg.error().str());
      report(edit::write_claude_agents(root, *cfg));
    }
  });
});

AutoRegister reg_init([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("init", "create a target project");
  static std::string dir;
  static std::string idea;
  static std::string lang;
  static std::string ai_opt;
  cmd->add_option("dir", dir, "project directory (its name becomes the project id)")->required();
  cmd->add_option("--idea", idea, "one-line idea (can be set later by karkas design)");
  cmd->add_option("--lang", lang, "language(s) of the project, e.g. cpp, python, \"javascript html css\", rust, go, or auto");
  cmd->add_option("--ai", ai_opt, project::own_agents_on() ? "AI setup: auto (default) | none | <provider> (deepseek, openai, gemini, ollama...) | mcp:<client>"
                                                         : "AI setup: auto (default) | none | mcp:<client> (claude, cursor, codex...)");
  static bool notes = false;
  static bool code_project = false;
  cmd->add_flag("--notes", notes, "a notes project: text notes linked by [[name]] (default: when the folder holds .txt notes and no code)");
  cmd->add_flag("--code", code_project, "a code project even when the folder holds only .txt notes");
  cmd->callback([&app] {
    const bool names_api = !ai_opt.empty() && ai_opt != "auto" && ai_opt != "none" && !ai_opt.starts_with("mcp:");
    if (names_api && !project::own_agents_on()) die(project::kOwnAgentsOff);  // before anything is made (docs/adr/0128)
    fs::path root = base::normalize(dir);
    auto kind = notes ? edit::ProjectKind::Notes : code_project ? edit::ProjectKind::Code : edit::ProjectKind::Auto;
    edit::InitOptions init_opts;
    if (ai_opt == "mcp:claude") init_opts.write_claude = true;
    auto r = edit::init_project(root, idea, kind, lang, init_opts);
    if (!r) die(r.error().message);
    for (const auto& f : r->written) std::cout << "wrote " << f << "\n";
    setup_logging(app, root, false);

    // The user's own AI does the work (docs/adr/0123): it is connected, no key that lies about makes agents of Karkas.
    const auto made = project::load_config(root);
    const bool own_ai = made && made->tool();
    std::string client = "claude";
    if (own_ai && (ai_opt.empty() || ai_opt == "auto")) {
      const auto found = models::discover_clients({.project_root = root, .probe_local = false});
      if (const auto it = std::ranges::find_if(found, [](const auto& c) { return c.found && c.id != "generic"; }); it != found.end()) client = it->id;
    } else if (ai_opt != "none") {  // auto-configure, or apply an explicit --ai (docs/adr/0055)
      if (ai_opt.starts_with("mcp:")) {
        client = ai_opt.substr(4);
        auto cr = models::connect_mcp_client(root, client);
        if (!cr) die(cr.error().str());
        std::cout << "AI (MCP): " << cr->summary << "\n";
        if (client == "claude" && !r->notes) {
          (void)edit::write_agent_guide(root, "CLAUDE.md");
          if (auto cfg = project::load_config(root)) (void)edit::write_claude_agents(root, *cfg);
        }
      } else if (!ai_opt.empty() && ai_opt != "auto") {
        auto disc = models::discover({.project_root = root, .probe_local = true});
        const models::DiscoveredApi* found = disc.find_api(ai_opt);
        auto fallback = found == nullptr ? models::api_from_preset(ai_opt) : std::nullopt;
        if (found == nullptr && !fallback) die(fmt::format("unknown --ai provider '{}'", ai_opt));
        const models::DiscoveredApi& picked = found != nullptr ? *found : *fallback;
        auto ar = models::apply_api_preset(root, picked);
        if (!ar) die(ar.error().str());
        std::cout << "AI: " << *ar << "\n";
        if (!r->notes && disc.has_claude_code()) {
          if (auto cfg = project::load_config(root)) (void)edit::write_claude_agents(root, *cfg);
        }
      } else {
        auto disc = models::discover({.project_root = root, .probe_local = true});
        if (const auto* best = disc.best_api()) {
          if (auto ar = models::apply_api_preset(root, *best)) {
            std::cout << "AI: " << *ar << "\n";
            if (!r->notes && disc.has_claude_code()) {
              if (auto cfg = project::load_config(root)) (void)edit::write_claude_agents(root, *cfg);
            }
          }
        } else {
          const models::DiscoveredClient* first_client = nullptr;
          for (const auto& c : disc.clients) {
            if (c.found && c.id != "generic") {
              first_client = &c;
              break;
            }
          }
          if (first_client != nullptr) {
            std::cout << fmt::format("AI: found {} ({}) — run `karkas ai connect {}` or `karkas ai use <provider>`\n",
                                     first_client->name, first_client->id, first_client->id);
          } else {
            std::cout << "AI: none detected — run `karkas ai` or open Project -> AI in karkas-gui\n";
          }
        }
      }
    }

    std::cout << "initialized " << r->name << (r->notes ? " (notes)" : "") << " in " << root.string() << "\n";
    if (r->notes) {
      if (!r->imported.empty()) std::cout << "cards for the notes already there: " << r->imported.size() << " (the files stay in place)\n";
      std::cout << "next: karkas gui   (write notes; [[name]] links one note to another)\n";
    } else if (r->existing_code) {
      if (!r->langs.empty()) std::cout << "languages: " << base::join(r->langs, " ") << " (lang of project.ksl)\n";
      std::cout << "next: karkas import   (existing code becomes blocks; files stay where they are)\n";
      if (std::find(r->langs.begin(), r->langs.end(), "cpp") == r->langs.end()) {
        std::cout << "then: set [project] build_command and [test] command in karkas.toml (Karkas generates builds for C++ only)\n";
      }
    } else if (own_ai && !ai_opt.starts_with("mcp:") && project::load_config(root)->tool()) {
      std::cout << fmt::format("next: karkas ai connect {}   then tell it in its own chat what you want\n", client);
    } else if (own_ai && ai_opt.starts_with("mcp:")) {
      std::cout << fmt::format("next: tell {} in its own chat what you want\n", models::mcp_client_name(client));
    } else {
      std::cout << "next: karkas design \"<idea>\"\n";
    }
  });
});

}  // namespace
}  // namespace kk::cli
