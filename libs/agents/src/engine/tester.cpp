#include "kk/agents/tester.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/router.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/whole.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The tester writes Karkas's contract tests; an imported block has none: the project's own build and
// tests check it (ADR 0016, 0027).
constexpr const char* kImportedNoTester =
    "block is imported code (files): it has no Karkas contract tests, the project's own build and tests check it (docs/adr/0027)";

}  // namespace

std::vector<std::string> tests_of_no_block(const core::Schema& s, const std::string& test_dir, const std::string& text) {
  std::vector<std::string> out;
  if (test_dir.empty()) return out;
  std::set<std::string> listed;
  for (const auto& b : s.blocks) {
    for (const auto& f : b.file_list()) listed.insert(f);
  }
  auto strip = [](std::string w, std::string_view chars) {
    while (!w.empty() && chars.find(w.front()) != std::string_view::npos) w.erase(0, 1);
    while (!w.empty() && chars.find(w.back()) != std::string_view::npos) w.pop_back();
    return w;
  };
  auto add_unique = [&](const std::string& rel) {
    if (!rel.empty() && !listed.contains(rel) && std::find(out.begin(), out.end(), rel) == out.end()) out.push_back(rel);
  };
  const std::string clean_dir = strip(test_dir, "/");
  const std::string prefix = clean_dir + "/";
  std::string word;
  auto take = [&] {
    auto w = strip(word, "\"'`()[]{}<>:;,");
    word.clear();
    if (w.starts_with("./")) w = w.substr(2);
    w = strip(w, ".:;,");
    if (!w.starts_with(prefix)) return;
    std::error_code ec;
    if (fs::is_regular_file(s.root / w, ec)) add_unique(w);
  };
  for (char c : text) {
    if (std::isspace(static_cast<unsigned char>(c)) != 0) {
      take();
    } else {
      word += c;
    }
  }
  take();

  // Test runners often print only the filename ("FAIL: ws_anim_test.sh") or stem ("--- FAIL: ws_anim_test")
  // without the test_dir prefix (bugs.txt 26, T-0006).
  auto has_token = [&](std::string_view needle, bool allow_dot) {
    if (needle.empty()) return false;
    auto is_name_char = [allow_dot](char ch) {
      auto u = static_cast<unsigned char>(ch);
      return std::isalnum(u) != 0 || ch == '_' || ch == '-' || (allow_dot && ch == '.');
    };
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
      bool left_ok = pos == 0 || !is_name_char(text[pos - 1]);
      std::size_t end = pos + needle.size();
      bool right_ok = end >= text.size() || !is_name_char(text[end]);
      if (left_ok && right_ok) return true;
      pos += 1;
    }
    return false;
  };
  std::error_code ec;
  const fs::path abs_dir = s.root / clean_dir;
  if (fs::is_directory(abs_dir, ec)) {
    std::vector<fs::path> candidates;
    for (auto it = fs::recursive_directory_iterator(abs_dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      if (it->is_regular_file(ec)) candidates.push_back(it->path());
    }
    std::sort(candidates.begin(), candidates.end());
    for (const auto& f : candidates) {
      auto rel = core::rel_str(s.root, f);
      if (listed.contains(rel)) continue;
      auto fname = f.filename().string();
      auto stem = f.stem().string();
      if (core::contains(text, rel) || has_token(fname, true) ||
          (stem.size() >= 5 && stem.find_first_of("_-") != std::string::npos && has_token(stem, false))) {
        add_unique(rel);
      }
    }
  }
  return out;
}

LeafOutcome run_behavior_tester(Desk& desk, const std::string& block, const std::string& tid, const std::string& what) {
  LeafOutcome out;
  auto s = desk.schema();
  if (!s) {
    out.status = "failed";
    out.cause = s.error().message;
    return out;
  }
  std::error_code ec;
  const fs::path dir = desk.root / desk.cfg.test_dir;
  fs::create_directories(dir, ec);
  std::string ctx = context_for(desk, Role::Tester, block);
  ctx += fmt::format("--- the project's test folder: {} (write your test there, as a new file)\n", desk.cfg.test_dir);
  std::vector<fs::path> existing;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (e.is_regular_file(ec)) existing.push_back(e.path());
  }
  std::sort(existing.begin(), existing.end());
  for (const auto& f : existing) ctx += "  " + core::rel_str(desk.root, f) + "\n";
  if (!existing.empty()) {
    // The shortest existing test shows the format best.
    auto shortest = *std::min_element(existing.begin(), existing.end(), [](const fs::path& a, const fs::path& b) {
      std::error_code e1;
      return fs::file_size(a, e1) < fs::file_size(b, e1);
    });
    ctx += "--- an existing test: " + core::rel_str(desk.root, shortest) + "\n" + shorten(core::read_file(shortest).value_or(""), 6000) + "\n";
  }
  if (!desk.cfg.test_guide.empty()) {
    ctx += "--- how a test of this project is written (" + desk.cfg.test_guide + ")\n" +
           shorten(core::read_file(desk.root / desk.cfg.test_guide).value_or("(the guide file is missing)"), 12000) + "\n";
  }
  AgentSpec spec;
  spec.role = Role::Tester;
  spec.role_name = "tester";
  spec.block = block;
  spec.ticket = tid;
  spec.tier = desk.tier_for("tester", "cheap", block);
  spec.system_text = desk.prompt("tester_imported", {{"block", block}});
  spec.context_text = ctx;
  spec.task_text = "--- task\n" + what + "\n--- last build/test\n" + desk.last_tests(block);
  spec.max_steps = std::max(desk.cfg.max_steps_tester, desk.cfg.max_steps_worker);  // it reads the code it tests
  spec.max_tokens = desk.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  Sandbox sb(*s, block, Role::Tester);
  sb.allow_write_dir(dir);
  LeafToolHost host(std::move(sb), Role::Tester, *desk.tests, {block});
  auto res = desk.runner().run(spec, host);
  out.tokens = res.tokens;
  out.cost = res.cost;
  out.tier = spec.tier;
  out.attempts = 1;
  if (res.terminal_tool == "report") {
    auto rep = json::parse(res.terminal_input, nullptr, false);
    out.status = rep.is_object() ? rep.value("status", "done") : "done";
    if (rep.is_object()) {
      out.cause = sget(rep, "cause");
      out.fix = sget(rep, "fix");
      out.files = sget(rep, "files");
    }
  } else {
    out.status = res.outcome == "cancelled" ? "cancelled" : "failed";
    out.cause = res.outcome;
  }
  out.test_text = host.last_test_text();
  return out;
}

LeafOutcome run_tester(Desk& desk, const std::string& block, const std::string& tid, bool integration,
                       const std::string& fix_task) {
  LeafOutcome out;
  auto s = desk.schema();
  if (!s) {
    out.status = "failed";
    out.cause = s.error().message;
    return out;
  }
  const auto* b = s->find(block);
  if (b == nullptr) {
    out.status = "failed";
    out.cause = "unknown block";
    return out;
  }
  if (b->external()) {
    out.status = "failed";
    out.cause = kImportedNoTester;
    return out;
  }
  if (!integration) (void)code::write_mocks(*s, block);
  // A model pinned for the block, then the role of [roles]; the defaults only when neither
  // is configured (a project on other models never falls back to a hard-coded tier).
  std::string tier = integration ? desk.tier_for("integration_tester", "medium", block)
                                 : desk.tier_for("tester", b->est.value == "L" ? "medium" : "cheap", block);
  AgentSpec spec;
  spec.role = Role::Tester;
  spec.role_name = integration ? "integration_tester" : "tester";
  spec.block = block;
  spec.ticket = tid;
  spec.tier = tier;
  spec.system_text = desk.prompt(integration ? "integration_tester" : "tester", {{"block", block}});
  spec.context_text = context_for(desk, Role::Tester, block);
  spec.task_text = integration ? fmt::format("Write the integration tests of group {} now.", block)
                               : "Write the contract tests of this leaf now: one TEST_CASE per inv of the card.";
  if (!fix_task.empty()) {
    spec.task_text.clear();
    if (!tid.empty()) {
      if (auto t = desk.tickets.load(tid)) spec.task_text = core::path_view(*t, block) + "\n";
    }
    spec.task_text += "--- task\n" + fix_task + "\n--- last build/test\n" + desk.last_tests(block);
  }
  spec.max_steps = desk.cfg.max_steps_tester;
  spec.max_tokens = desk.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  // A tester with a task of a ticket (correct a test, cover new invariants) starts at its tier and
  // escalates on failure like a worker (ADR 0026): leaf work starts cheap, a hard test goes up.
  const bool may_escalate = !tid.empty() && !fix_task.empty();
  const std::string base_task = spec.task_text;
  std::string history;
  for (int attempt = 1; attempt <= 3; ++attempt) {
    spec.tier = tier;
    spec.attempt = attempt;
    spec.task_text = history.empty() ? base_task : base_task + "\n--- previous attempts (do not repeat them)\n" + history;
    LeafToolHost host(Sandbox(*s, block, Role::Tester), Role::Tester, *desk.tests, {block});
    auto res = desk.runner().run(spec, host);
    out.tokens += res.tokens;
    out.cost += res.cost;
    out.tier = tier;
    out.attempts = attempt;
    out.reads.insert(out.reads.end(), res.reads.begin(), res.reads.end());
    if (res.terminal_tool == "report") {
      auto rep = json::parse(res.terminal_input, nullptr, false);
      out.status = rep.is_object() ? rep.value("status", "done") : "done";
      if (rep.is_object()) {
        out.tests = sget(rep, "tests");
        out.cause = sget(rep, "cause");
        out.fix = sget(rep, "fix");
        out.files = sget(rep, "files");
      }
    } else {
      out.status = res.outcome == "cancelled" ? "cancelled" : "failed";
      out.cause = res.outcome;
    }
    out.test_text = host.last_test_text();
    if (out.status != "failed" || !may_escalate) return out;
    auto nt = next_tier(desk.cfg, tier);
    if (nt.empty() || desk.cfg.tier(nt) == nullptr) return out;
    history += fmt::format("attempt {} ({}): {} -> {}\n", attempt, tier, shorten(out.cause, 200), shorten(out.test_text, 200));
    desk.say(fmt::format("tester {}: escalating {} -> {}", block, tier, nt));
    desk.trail(tid, level_entry(core::trail_level(block), spec.role_name,
                           {{"at", block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", "failed"}}));
    tier = nt;
  }
  return out;
}

}  // namespace kk::agents
