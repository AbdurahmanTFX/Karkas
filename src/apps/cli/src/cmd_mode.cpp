// karkas mode [tool|api|mcp] [--client any|claude] [--fit] — who does the work: "tool", the AI of the user in its own chat (docs/adr/0123);
// else the agents of Karkas, and where the answers of their model come from (ADR 0024, ADR 0055):
// "api", Karkas calls the models of [models.*]; "mcp", any connected MCP client is their model
// and serves their turns. The same engine and protocol in both; each mode has its own model maps.
#include <fmt/format.h>

#include <iostream>

#include "app.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/models/clients.hpp"
#include "kk/project/config.hpp"
#include "kk/project/own_agents.hpp"

namespace kk::cli {
namespace {

void print_maps(const project::Config& cfg) {
  if (cfg.tool()) {
    std::cout << "mode tool — your AI does the work in its own chat, Karkas gives it the schema, the checks (kk_done) and the way back (karkas undo)\n"
              << "changes of the schema: " << (cfg.auto_approve ? "applied at once ([agents] auto_approve)" : "wait for you (karkas approve C-NNNN)") << "\n"
              << "connect an AI: karkas ai connect claude (or cursor, codex, ...)\n";
    for (const auto& [block, ai] : cfg.block_tiers) std::cout << fmt::format("{} belongs to {} (karkas hand {} \"<the task>\")\n", block, ai, block);
    return;
  }
  auto tier_text = [&](const std::string& tier) {
    if (tier == "auto") return std::string("auto (routing by the size of the task)");
    const auto* t = cfg.tier(tier);
    if (t == nullptr) {
      const auto own = cfg.role_tier(tier);
      if (!own) return tier + " (not in [models])";
      if (!cfg.mcp_claude_only()) return tier + " (client chooses model)";
      return tier + (own->model.empty() ? " = Claude Code's default model" : " = " + own->model + "  ([models.mcp_claude])");
    }
    std::string s = tier + " = " + (t->is_mcp() ? models::tier_display_model(*t) : t->model);
    if (cfg.mcp()) {
      if (!t->claude_model().empty()) {
        s += "  → subagent " + project::subagent_name(tier);
      } else if (t->is_mcp()) {
        s += t->bound_client().empty() ? "  (any MCP client)" : "  (a session of " + models::mcp_client_name(t->bound_client()) + ")";
      } else if (cfg.mcp_claude_only()) {
        s += "  (not a Claude model: no Claude Code subagent)";
      } else {
        s += "  (MCP client hint)";
      }
    }
    return s;
  };
  std::string mcp_desc = cfg.mcp_claude_only()
                             ? "MCP client (Claude Code subagents): kk_task / kk_debug, then kk_agent_next / kk_agent_act"
                             : "any MCP client (Antigravity, Cursor, VS Code, Codex, Gemini CLI, Claude Code...): kk_agent_next / kk_agent_act";
  std::cout << fmt::format("mode {}{} — {}\n", cfg.agents_mode, cfg.mcp() ? " (client=" + cfg.mcp_client + ")" : "",
                           cfg.mcp() ? mcp_desc : "Karkas calls the models itself (keys from the environment)");
  std::string prefix = cfg.mcp() ? "mcp." : "";
  std::cout << "[" << prefix << "levels]\n";
  if (cfg.levels.empty()) std::cout << "  (none: roles and routing decide)\n";
  for (const auto& [lv, t] : cfg.levels) std::cout << fmt::format("  {} = {}\n", lv, tier_text(t));
  std::cout << "[" << prefix << "roles]\n";
  for (const auto& [role, t] : cfg.roles) std::cout << fmt::format("  {} = {}\n", role, tier_text(t));
  if (!cfg.block_tiers.empty()) {
    std::cout << "[" << prefix << "blocks]\n";
    for (const auto& [b, t] : cfg.block_tiers) std::cout << fmt::format("  {} = {}\n", b, tier_text(t));
  }
  std::cout << "escalation: " << (cfg.escalate.empty() ? std::string("local → cheap → medium → strong") : base::join(cfg.escalate, " → ")) << "\n";
}

// What the files of the settings say; load_config makes "tool" of it where the agents of Karkas are switched off.
std::string said_mode(const project::Config& cfg) {
  project::Config said;
  said.agents_mode = "tool";
  for (const auto& f : cfg.sources) {
    if (const auto text = base::read_file(f)) (void)project::apply_config_text(said, *text, f);
  }
  return said.agents_mode;
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("mode", "who does the work: tool (your AI in its own chat, Karkas is its tool) | api, mcp (Karkas's own agents, their "
                                         "models called by Karkas or answered by an MCP client)");
  if (!project::own_agents_on()) cmd->group("");  // nothing to choose now: not shown, it says why (docs/adr/0128)
  static std::string mode;
  static std::string client;
  static bool fit = false;
  cmd->add_option("mode", mode, "tool | api | mcp (none: show the mode and its models)")->check(CLI::IsMember({"tool", "api", "mcp"}));
  cmd->add_option("--client", client, "MCP client policy: any (default, any MCP client) | claude (Claude Code subagents per tier)")
      ->check(CLI::IsMember({"any", "claude"}));
  cmd->add_flag("--fit", fit, "fit the models of mode mcp to those of mode api");
  cmd->callback([&app] {
    auto root = app.root();
    if (!project::own_agents_on() && (mode == "api" || mode == "mcp" || !client.empty() || fit)) die(project::kOwnAgentsOff);
    if (!mode.empty()) {
      if (auto r = project::write_config_value(root, "agents", "mode", mode); !r) die(r.error().str());
    }
    if (!client.empty()) {
      if (auto r = project::write_config_value(root, "agents", "client", client); !r) die(r.error().str());
    }
    if (fit) {
      auto cfg = project::load_config(root);
      if (!cfg) die(cfg.error().str());
      auto text = base::read_file(root / "karkas.toml");
      if (!text) die(text.error().str());
      auto out = project::write_mcp_maps(*text, project::mcp_maps_from_api(*cfg));
      if (!out) die(out.error().str());
      if (auto w = base::write_file(root / "karkas.toml", *out); !w) die(w.error().str());
      std::cout << "fitted [mcp.levels] [mcp.roles] [mcp.blocks] to the API models\n";
    }
    auto cfg = project::load_config(root);
    if (!cfg) die(cfg.error().str());
    if (const auto said = said_mode(*cfg); !project::own_agents_on() && said != "tool") std::cout << "the settings say mode = \"" << said << "\": " << project::kOwnAgentsOff << "\n";
    print_maps(*cfg);
    // Claude Code subagents are synced only when client = "claude" or .claude/agents/ already exists.
    if (cfg->mcp_claude_only() || std::filesystem::exists(root / ".claude" / "agents")) {
      if (auto g = edit::write_claude_agents(root, *cfg); g && !g->written.empty()) {
        std::cout << "wrote the Claude Code subagents (.claude/agents/): " << base::join(g->written, ", ") << "\n";
      }
    }
  });
});

}  // namespace
}  // namespace kk::cli
