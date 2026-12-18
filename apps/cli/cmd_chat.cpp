// karkas chat — what the chats of Claude Code on this project cost, and the hooks that keep them short (docs/adr/0088).
// karkas code — one function instead of a whole file; karkas fix — the repairs that need no model.
#include <fmt/format.h>

#include <iostream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "app.hpp"
#include "kk/agents/repair.hpp"
#include "kk/agents/testing.hpp"
#include "kk/core/config.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/schema.hpp"
#include "kk/index/index.hpp"
#include "kk/llm/discover.hpp"
#include "kk/metrics/chat.hpp"

namespace kk::cli {

void add_list_prices(core::Config& cfg) {
  const auto* p = llm::find_provider_preset("anthropic");
  if (p == nullptr) return;
  for (const auto* m : {&p->strong, &p->medium, &p->cheap}) {
    core::Price x;
    x.input = m->input_price;
    x.output = m->output_price;
    x.cache_read = m->cache_read;
    cfg.prices.try_emplace(m->model, x);  // a price of the project wins
  }
}

namespace {

using json = nlohmann::json;

// What Claude Code sends a hook on stdin. A hook never stands in the way: whatever it cannot read, it says nothing.
json hook_input() {
  const std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
  auto j = json::parse(text, nullptr, false);
  return j.is_object() ? j : json::object();
}

std::string text_of(const json& j, const char* key) {
  auto it = j.find(key);
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

void stop_hook(const core::Config& cfg) {
  const auto log = text_of(hook_input(), "transcript_path");
  if (log.empty()) return;
  auto u = metrics::chat_usage(log);
  if (!u) return;
  if (auto hint = metrics::chat_hint(cfg, *u); !hint.empty()) std::cout << json{{"systemMessage", hint}}.dump() << "\n";
}

void read_hook(const core::Config& cfg, const fs::path& root) {
  const auto in = hook_input();
  if (!in.contains("tool_input") || !in["tool_input"].is_object()) return;
  const auto& t = in["tool_input"];
  const auto file = text_of(t, "file_path");
  if (file.empty()) return;
  const auto hint = metrics::read_hint(cfg, root, file, t.contains("offset") || t.contains("limit"));
  if (hint.empty()) return;
  std::cout << json{{"hookSpecificOutput",
                     {{"hookEventName", "PreToolUse"}, {"permissionDecision", "deny"}, {"permissionDecisionReason", hint}}}}
                   .dump()
            << "\n";
}

AutoRegister reg_chat([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("chat", "what the chats of Claude Code on this project cost: steps, tokens a step, size, money at list prices");
  static bool stop = false;
  static bool read = false;
  static int last = 10;
  cmd->add_option("--last", last, "how many chats, the newest first")->check(CLI::Range(1, 1000));
  cmd->add_flag("--stop-hook", stop, "the Stop hook of Claude Code (karkas ai connect claude): says when a new chat is cheaper");
  cmd->add_flag("--read-hook", read, "the hook before a Read: a big code file is read in pieces");
  cmd->callback([&app] {
    const bool hook = stop || read;
    if (hook && app.project_opt.empty() && !core::find_project_root(fs::current_path())) return;
    auto root = app.root();
    auto cfg = core::load_config(root);
    if (!cfg) {
      if (hook) return;
      die(cfg.error().str());
    }
    if (stop) return stop_hook(*cfg);
    if (read) return read_hook(*cfg, root);
    add_list_prices(*cfg);
    const auto all = metrics::project_chats(root, {}, static_cast<std::size_t>(last));
    if (all.empty()) {
      std::cout << "no chat of Claude Code found for this project (" << metrics::chats_dir(root).string() << ")\n";
      return;
    }
    for (const auto& u : all) {
      const auto t = core::local_tm(static_cast<std::time_t>(u.at));
      std::cout << fmt::format("{:04}-{:02}-{:02} {:02}:{:02}  {}  {} (began with {}K)\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min,
                               u.model, metrics::chat_line(*cfg, u), (u.first + 500) / 1000);
    }
  });
});

AutoRegister reg_code([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("code", "the code of one function or class of a block, with file and lines; without a name, what the block defines");
  static std::string block, name;
  cmd->add_option("block", block, "block id, with what is inside it; root = the whole project")->required();
  cmd->add_option("name", name, "step, Player::step");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto r = open_index(root)->code_of(block, name);
    if (!r) die(r.error().message);
    std::cout << *r;
  });
});

AutoRegister reg_fix([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("fix", "repairs what needs no model: a page that names a file which lies elsewhere, a forgotten include of the standard "
                                        "library (builds the project to find them)");
  cmd->callback([&app] {
    auto root = app.root();
    setup_logging(app, root, false);
    auto cfg = core::load_config(root);
    if (!cfg) die(cfg.error().str());
    agents::TestService svc(root, *cfg);
    int done = 0;
    for (int n = 0; n < 3; ++n) {
      auto schema = core::load_schema(root);
      if (!schema) die(schema.error().str());
      auto run = svc.check_project();  // a project that cannot be built still has its pages
      const auto fixed = agents::fix_simple(*schema, run ? *run : agents::TestRun{});
      for (const auto& f : fixed) std::cout << "fixed " << f << "\n";
      done += static_cast<int>(fixed.size());
      if (fixed.empty()) {
        if (run && !run->build_ok) std::cout << "the build still fails: " << run->build_summary << "\n";
        break;
      }
    }
    if (done == 0) std::cout << "nothing the program can repair by itself\n";
  });
});

}  // namespace
}  // namespace kk::cli
