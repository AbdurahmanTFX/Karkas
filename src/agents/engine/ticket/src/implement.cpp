#include "kk/agents/implement.hpp"

#include <algorithm>
#include <expected>
#include <fmt/format.h>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <semaphore>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/designer.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/whole.hpp"
#include "kk/agents/worker.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/tickets.hpp"
#include "kk/project/validate.hpp"

namespace kk::agents {

Result<std::string> implement(Desk& desk, const std::string& target) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  std::string scope = target == "all" ? "" : target;
  auto issues = project::check_schema(*s);
  if (project::has_errors(issues)) return kk::fail("implement", "schema errors block the agents:\n" + issues_text(issues) + kCorrectCards);
  if (project::flat_blocks(s->project)) return implement_flat(desk, target);
  auto st = project::StateStore(desk.root).load();
  auto files = analysis::collect_code_files(*s);
  std::vector<std::string> leaves;
  std::vector<std::string> not_frozen;
  for (const auto& b : s->blocks) {
    if (!project::Schema::is_under(scope, b.id)) continue;
    bool impl_needed = b.kind == project::BlockKind::Leaf ||
                       (b.kind == project::BlockKind::Shared && std::any_of(b.ports.begin(), b.ports.end(), [](const project::Port& p) {
                          return p.dir == project::PortDir::Fn;
                        }));
    if (!impl_needed) continue;
    leaves.push_back(b.id);
    if ((!st || !st->frozen_api.contains(b.id)) && !project::flat_block(s->project, b) && !analysis::without_headers(files, b.id)) not_frozen.push_back(b.id);
  }
  if (!not_frozen.empty()) {
    return kk::fail("implement", s->project.dirs.api + "/ is not frozen for: " + base::join(not_frozen, ", ") + " (karkas approve api)");
  }
  (void)edit::write_probe(*s);
  (void)edit::write_skel(*s, scope.empty() ? "all" : scope);
  (void)edit::write_mocks(*s, scope.empty() ? "all" : scope);
  (void)edit::write_cmake(*s);
  desk.reindex();
  std::string out;
  std::mutex out_mu;
  auto parallel = [&](const std::vector<std::string>& items, const std::function<std::string(const std::string&)>& fn) {
    std::counting_semaphore<64> sem(std::clamp(desk.cfg.max_parallel_agents, 1, 64));
    std::vector<std::future<void>> futs;
    for (const auto& id : items) {
      futs.push_back(std::async(std::launch::async, [&, id] {
        sem.acquire();
        auto line = base::cancel_requested() ? fmt::format("{}: skipped (stopped by the user)\n", id) : fn(id);
        sem.release();
        std::lock_guard lk(out_mu);
        out += line;
      }));
    }
    for (auto& f : futs) f.get();
  };
  auto has_contract = [&](const std::string& id) {
    if (analysis::without_headers(files, id) && std::ranges::any_of(files, [&](const auto& f) { return f.block == id && f.role == "test"; })) return true;
    auto dir = s->block_dir(id) / s->project.dirs.tests / "contract";
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      if (project::is_code_file(e.path())) return true;
    }
    return false;
  };
  // Phase 1: contract tests before the implementation (12.1); none while the tester is switched off (docs/adr/0093).
  std::vector<std::string> need_tests;
  for (const auto& id : leaves) {
    const auto* b = s->find(id);
    if (b->kind == project::BlockKind::Leaf && !project::flat_block(s->project, *b) && !has_contract(id)) need_tests.push_back(id);
  }
  if (!desk.cfg.tester_on && !need_tests.empty()) {
    out += fmt::format("no contract tests for {} leaves: the tester is switched off\n", need_tests.size());
    need_tests.clear();
  }
  desk.say(fmt::format("implement: {} leaves, {} need contract tests", leaves.size(), need_tests.size()));
  parallel(need_tests, [&](const std::string& id) {
    auto r = run_tester(desk, id, "");
    return fmt::format("tester {}: {} tier={} ${:.4f}\n", id, r.status, r.tier, r.cost);
  });
  if (auto s2 = desk.schema()) {
    (void)edit::write_mocks(*s2, scope.empty() ? "all" : scope);
    (void)edit::write_cmake(*s2);
  }
  desk.reindex();
  // Code that is there is tested before anybody is paid to write it (T-0025): those whose tests pass need no worker. A node of the shop
  // came with its code and its tests, it is looked at with the whole project below (docs/adr/0096).
  std::set<std::string> whole;
  {
    std::vector<std::string> there;
    {
      std::lock_guard lk(desk.mu);
      const auto snap = desk.idx->snapshot();
      for (const auto& id : leaves) {
        const auto* row = snap.block(id);
        if (row == nullptr || row->status != "implemented") continue;
        if (s->find(id)->from_shop()) whole.insert(id);
        else there.push_back(id);
      }
    }
    if (!there.empty() && !base::cancel_requested()) {
      if (const auto run = desk.tests->build_and_test(there)) {
        std::ranges::copy_if(there, std::inserter(whole, whole.end()), [&](const std::string& id) { return build::block_ok(*run, id); });
      }
      desk.reindex();
    }
  }
  // Phase 2: workers, in parallel: interfaces are frozen, so every leaf only needs
  // the api/ of its neighbors (13.1 step 9).
  std::vector<std::string> todo;
  {
    std::lock_guard lk(desk.mu);
    auto snap = desk.idx->snapshot();
    for (const auto& id : leaves) {
      const auto* row = snap.block(id);
      if (!whole.contains(id) && (row == nullptr || row->status != "passing")) todo.push_back(id);
    }
  }
  if (base::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  parallel(todo, [&](const std::string& id) {
    const bool flat = project::flat_block(s->project, *s->find(id));
    auto r = run_worker(desk, {.block = id,
                               .task = flat ? std::string("Write this block: every function and guarantee of its card, and the tests of them.")
                                            : project::in_own_folders(has_contract(id) ? "Implement the api/ contract of this leaf in impl/ so that every contract test passes."
                                                                                : "Implement the api/ contract of this leaf in impl/: every function and guarantee of its card.",
                                                               s->project.dirs)});
    return fmt::format("worker {}: {} tier={} attempts={} ${:.4f}\n", id, r.status, r.tier, r.attempts, r.cost);
  });
  desk.reindex();
  if (base::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  // Phase 3: composition root by a medium worker (13.1 step 10).
  for (const auto& b : s->blocks) {
    if (b.kind != project::BlockKind::Entry || !project::Schema::is_under(scope, b.id)) continue;
    auto impl_files = analysis::collect_code_files(*s);
    bool skeleton = std::none_of(impl_files.begin(), impl_files.end(), [&](const analysis::CodeFile& f) {
      return f.block == b.id && f.role == "impl" && !f.skeleton;
    });
    if (!skeleton) continue;
    auto r = run_worker(desk, {.block = b.id, .task = "Write the composition root: create all leaves and wire them along the links.", .prompt = "composer", .tier = desk.tier_for("composer", "medium", b.id)});
    out += fmt::format("composer {}: {} ${:.4f}\n", b.id, r.status, r.cost);
  }
  // Phase 4: integration tests of groups (12.3), unless the tester is switched off (docs/adr/0093).
  std::vector<std::string> groups;
  for (const auto& b : s->blocks) {
    if (!desk.cfg.tester_on) break;
    if (b.kind != project::BlockKind::Group || !project::Schema::is_under(scope, b.id) || b.id == "shared") continue;
    auto dir = desk.root / "tests" / "integration" / b.id;
    std::error_code ec;
    if (!fs::exists(dir, ec)) groups.push_back(b.id);
  }
  if (base::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  parallel(groups, [&](const std::string& id) {
    auto r = run_tester(desk, id, "", true);
    return fmt::format("integration tester {}: {} ${:.4f}\n", id, r.status, r.cost);
  });
  auto fin = desk.tests->build_and_test(scope.empty() ? std::vector<std::string>{} : std::vector<std::string>{scope});
  desk.reindex();
  out += fin ? fin->text : "final test run failed: " + fin.error().message + "\n";
  if (fin && fin->ok && scope.empty()) {
    out += design_after_implement(desk, s->project.idea.value, [&]() -> std::string {
      auto now = desk.tests->build_and_test({});
      desk.reindex();
      if (!now) return "the project could not be checked: " + now.error().message;
      return now->ok ? std::string() : shorten(now->text, 400);
    }, nullptr);
  }
  out += analysis::Views(*desk.idx).status().value_or("");
  return out;
}

Result<std::string> implement_flat(Desk& desk, const std::string& target) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  const std::string scope = target == "all" ? "" : target;
  if (!scope.empty() && s->find(scope) == nullptr) return kk::fail("implement", "unknown block " + scope);
  std::string out = desk.lay_nodes();
  if (auto g = edit::write_skel(*s, scope.empty() ? "all" : scope); g && !g->written.empty()) out += "generated: " + base::join(g->written, ", ") + "\n";
  desk.reindex();
  std::map<std::string, bool> written;  // block -> it has a file that is no skeleton
  std::vector<std::string> blocks, entries, styles;
  auto to_write = [&] {
    blocks.clear(), entries.clear(), styles.clear();
    written.clear();
    for (const auto& f : analysis::collect_code_files(*s)) {
      if (f.role != "test" && f.role != "mock" && !f.skeleton) written[f.block] = true;
    }
    std::lock_guard lk(desk.mu);
    const auto snap = desk.idx->snapshot();
    for (const auto& b : s->blocks) {
      if (!b.has_code() || b.external() || !project::Schema::is_under(scope, b.id)) continue;
      const auto* row = snap.block(b.id);
      const bool unfinished = row != nullptr && row->review.starts_with(project::kUnfinished);
      if (written[b.id] && !unfinished && (row == nullptr || row->status != "failing")) continue;
      (b.kind == project::BlockKind::Entry ? entries : project::is_style_block(s->project, b, desk.root) ? styles : blocks).push_back(b.id);
    }
    blocks = build::dependency_order(*s, std::move(blocks));
    return blocks.size() + entries.size() + styles.size();
  };
  // A small project is one session's work (docs/adr/0092); what it leaves unwritten goes to an agent per block.
  const auto scoped = project::scope_blocks(scope);
  if (const auto one = to_write() > 1 ? one_session(desk, *s, scoped) : std::nullopt) {
    const std::string tier = *one;
    std::string history;
    for (int n = 1; n <= 3 && !base::cancel_requested(); ++n) {
      std::vector<std::string> open = blocks;
      open.insert(open.end(), entries.begin(), entries.end());
      open.insert(open.end(), styles.begin(), styles.end());
      desk.say(fmt::format("implement: {} block(s) to write in one session, tier {}", open.size(), tier));
      auto r = run_builder(desk, "", "Write these blocks, every function and guarantee of their cards: " + base::join(open, ", ") +
                                     ". Then the whole program works when it is started, as the idea of the project says.",
                             scoped, tier, n, history, true, {});
      out += fmt::format("builder: {} tier={} ${:.4f}{}\n", r.status, r.tier, r.cost, r.status == "done" || r.status == "fixed" ? "" : "\n  " + shorten(r.cause, 300));
      desk.reindex();
      const auto left = to_write();
      if (r.status != "unfinished" || left == 0) break;
      history += fmt::format("session {}: ended on a limit ({}); files: {}\n", n, shorten(r.cause, 200), r.files.empty() ? "none" : r.files);
      if (r.files.empty()) break;
    }
  }
  if (const auto left = blocks.size() + entries.size() + styles.size(); left > 0 || out.empty()) desk.say(fmt::format("implement: {} block(s) to write", left));
  std::mutex out_mu;
  // What a written block still needs of others (`left`): the block reads it when its turn comes, the rest is a ticket.
  std::map<std::string, std::vector<std::string>> asked;
  auto wave = [&](const std::vector<std::string>& items, const std::string& task, const std::string& role) {
    std::counting_semaphore<64> sem(std::clamp(desk.cfg.max_parallel_agents, 1, 64));
    std::vector<std::future<void>> futs;
    for (const auto& id : items) {
      futs.push_back(std::async(std::launch::async, [&, id] {
        sem.acquire();
        std::string line = fmt::format("{}: skipped (stopped by the user)\n", id);
        if (!base::cancel_requested()) {
          std::vector<std::string> mine;
          {
            std::lock_guard lk(out_mu);
            mine = std::exchange(asked[id], {});
          }
          auto r = run_worker(desk, {.block = id,
                                    .task = mine.empty() ? task : task + "\nOther blocks need this from yours:\n- " + base::join(mine, "\n- "),
                                    .prompt = role,
                                    .tier = role == "composer" ? desk.tier_for("composer", "medium", id) : std::string()});
          line = fmt::format("{} {}: {} tier={} attempts={} ${:.4f}\n", role, id, r.status, r.tier, r.attempts, r.cost);
          const bool done = r.status == "done" || r.status == "fixed";
          if (!done && !r.cause.empty()) line += "  " + shorten(r.cause, 300) + "\n";
          std::lock_guard lk(out_mu);
          if (!done) asked[id].insert(asked[id].end(), mine.begin(), mine.end());
          for (const auto& [b, what] : r.left) {
            line += fmt::format("  {} still needs: {}\n", b, what);
            if (done && b != id) asked[b].push_back(fmt::format("{} (asked by {})", shorten(what, 300), id));
          }
        }
        sem.release();
        std::lock_guard lk(out_mu);
        out += line;
      }));
    }
    for (auto& f : futs) f.get();
    desk.reindex();
  };
  const std::string task =
      "Write this block: every function and guarantee of its card, in its folder, with unit tests of what can go wrong. The blocks it uses are "
      "written and in your context.";
  while (!blocks.empty() && !base::cancel_requested()) {
    // Everything that waits for none of the others; a circle goes one by one.
    std::vector<std::string> ready, rest;
    for (const auto& b : blocks) {
      const auto uses = build::written_before(*s, b);
      (std::any_of(blocks.begin(), blocks.end(), [&](const std::string& o) { return o != b && uses.contains(o); }) ? rest : ready).push_back(b);
    }
    if (ready.empty()) {
      ready.push_back(rest.front());
      rest.erase(rest.begin());
    }
    wave(ready, task, "worker");
    blocks = std::move(rest);
  }
  // Names that do not meet (docs/adr/0091): each worker was told once, so what is left is for the entry block, which passes the data on.
  auto unmet = [&] {
    std::vector<std::string> out_lines;
    auto now = desk.schema();
    if (!now) return out_lines;
    for (const auto& i : analysis::handed_key_issues(*now, analysis::collect_code_files(*now))) {
      if (project::Schema::is_under(scope, i.block)) out_lines.push_back(i.block + " " + i.message);
    }
    return out_lines;
  };
  if (entries.size() == 1) {
    for (auto& line : unmet()) asked[entries.front()].push_back(line + ": pass the data on under the names it reads, where it is the same thing");
  }
  if (!base::cancel_requested()) wave(entries, "Write the entry block: the whole program works when it is started, as the idea of the project says: " + s->project.idea.value, "composer");
  if (!base::cancel_requested()) {
    wave(styles, "Write the stylesheet: a finished look for everything the pages and scripts show, at phone and desktop width, with visible keyboard "
                 "focus. Style the class names and ids they use.", "worker");
  }
  if (base::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  auto run = desk.tests->check_project();
  desk.reindex();
  if (!run) return out + "the project could not be checked: " + run.error().message + "\n" + analysis::Views(*desk.idx).status().value_or("");
  build::Baseline clean;
  clean.known = true;
  auto v = judge(desk, *run, clean, {}, {}, {}, scope.empty());
  out += run->text;
  if (!v.open.empty() && scope.empty()) {
    out += "not whole yet: " + base::join(v.open, "; ") + "\n";
    // Only words for the build (build_ask): one agent over all blocks, and the ticket closes when the project is whole.
    auto t = agents::task(desk, "Fix the errors of the project until it builds and its tests pass", "", "");
    out += t ? *t : "the repair did not start: " + t.error().message + "\n";
  }
  std::string open;
  for (const auto& [b, whats] : asked) {
    for (const auto& w : whats) open += fmt::format("\n- {}: {}", b, w);
  }
  const auto names = unmet();
  if (!names.empty()) out += "names of data that do not meet (karkas check, D12):\n- " + base::join(names, "\n- ") + "\n";
  // A whole program with nothing left open: the designer looks at it (docs/adr/0093).
  if (v.open.empty() && open.empty() && scope.empty()) {
    std::string broken;
    out += design_after_implement(desk, s->project.idea.value, [&]() -> std::string {
      auto now = desk.tests->check_project();
      desk.reindex();
      if (!now) return "the project could not be checked: " + now.error().message;
      return base::join(judge(desk, *now, clean, {}, {}, {}, true).open, "; ");
    }, &broken);
    if (!broken.empty() && !base::cancel_requested()) {
      auto t = agents::task(desk, "Fix the errors of the project until it builds and its tests pass", "", "");
      out += t ? *t : "the repair did not start: " + t.error().message + "\n";
    }
  }
  if (!open.empty() && scope.empty() && !base::cancel_requested()) {
    for (const auto& n : names) open += "\n- " + n;
    auto t = agents::task(desk, "All blocks are written, and some still need something of others. Do what is not in place yet:" + open, "", "");
    out += t ? *t : "the ticket for the rest did not start: " + t.error().message + "\n";
  }
  out += analysis::Views(*desk.idx).status().value_or("");
  return out;
}

}  // namespace kk::agents
