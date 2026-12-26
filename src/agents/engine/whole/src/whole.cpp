#include "kk/agents/whole.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fmt/format.h>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/architect.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/marking.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/worker.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/team.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// One turn of an MCP client holds all of a session's text (McpTurns: 50,000 characters with the tools and the frame).
constexpr std::size_t kTurn = 40 * 1024;

// The project as files for the repair agent: its blocks, then the text of the files that count, `max` bytes in all.
std::string repair_context(const project::Schema& s, const Verdict& v, std::size_t max) {
  std::vector<std::string> ids;
  for (const auto& b : s.blocks) {
    if (b.has_code() && !b.external()) ids.push_back(b.id);
  }
  ids = build::dependency_order(s, std::move(ids));
  const auto files = analysis::collect_code_files(s);
  std::string out = "idea " + s.project.idea.value + "\n--- blocks (a block comes after the blocks it uses)\n";
  for (const auto& id : ids) {
    const auto* b = s.find(id);
    std::vector<std::string> own;
    for (const auto& f : files) {
      if (f.block == id && f.role != "mock") own.push_back(f.path.substr(std::min(f.path.size(), b->dir.size() + 1)));
    }
    out += fmt::format("{} ({}/, {}): {}; files: {}\n", id, b->dir, b->kind_name(), b->purpose.value, own.empty() ? "none" : base::join(own, " "));
  }
  // The blocks with something to fix and the headers they build on; the cards say what is right.
  std::set<std::string> hurt(v.run.broken.begin(), v.run.broken.end());
  for (const auto& l : v.open) {
    for (const auto& id : ids) {
      if (l.starts_with(id + " ") || l.starts_with(id + ":")) hurt.insert(id);
    }
  }
  std::set<std::string> used = hurt;
  const auto links = s.links();
  for (const auto& id : hurt) {
    if (s.find(id)->kind == project::BlockKind::Entry) {  // it may include every block: those its card names
      for (const auto& l : links) {
        if (l.src_block == id) used.insert(l.dst_block);
      }
    } else {
      for (auto& n : project::allowed_api_blocks(s, id, links)) used.insert(std::move(n));
    }
  }
  out += "--- cards\n";
  for (const auto& id : ids) {
    if (used.contains(id)) out += analysis::card_text_without_comments(*s.find(id)) + "\n";
  }
  out += "--- files (the text of what the errors are about; read_file for the rest)\n";
  std::size_t budget = max > out.size() ? max - out.size() : 0;
  auto add = [&](const std::string& id, const std::string& role, std::size_t one) {
    for (const auto& f : files) {
      if (f.block != id || f.role != role) continue;
      auto text = base::read_file(s.root / f.path).value_or("");
      if (text.size() > one || text.size() + 200 > budget) {
        out += fmt::format("=== {} ({} bytes; read_file)\n", f.path, text.size());
        continue;
      }
      budget -= text.size() + 200;  // with its line
      out += fmt::format("=== {}\n{}{}", f.path, text, text.ends_with("\n") ? "" : "\n");
    }
  };
  for (const auto& id : ids) {
    if (used.contains(id)) add(id, "api", 12 * 1024);
  }
  for (const auto& id : ids) {
    if (hurt.contains(id)) add(id, "impl", 16 * 1024);
  }
  return out;
}

// A run over several blocks at once, with what it wrote and reported.
LeafOutcome run_wide(Desk& desk, const AgentSpec& spec, LeafToolHost& host, const std::set<std::string>& frozen) {
  LeafOutcome out;
  out.status = "failed";
  out.tier = spec.tier;
  out.attempts = spec.attempt;
  if (const auto s = desk.schema(); s && spec.role == Role::Worker && desk.cfg.spec.worker_says &&
                                    std::ranges::any_of(s->blocks, [](const project::Block& b) { return !b.gives.empty(); })) {
    host.set_formulas([&](const json& said) {  // of the blocks this run wrote to
      std::set<std::string> blocks;
      if (const auto now = desk.schema()) {
        for (const auto& f : analysis::collect_code_files(*now)) {
          if (host.written().contains(f.path)) blocks.insert(f.block);
        }
      }
      return take_formulas(desk, {blocks.begin(), blocks.end()}, said);
    });
  }
  auto res = desk.run(spec, host);
  out.tokens = res.tokens;
  out.cost = res.cost;
  out.reads = res.reads;
  out.files = base::join(std::vector<std::string>(host.written().begin(), host.written().end()), ", ");
  for (const auto& gone : host.removed()) desk.note(spec.ticket, gone);
  if (auto now = desk.schema(); now && host.api_written()) {
    // As after a worker (ADR 0020, 0029): constants of a frozen api/ keep it frozen; with auto_approve the program
    // freezes the api/ it let the agent change.
    const auto files = analysis::collect_code_files(*now);
    for (const auto& b : now->blocks) {
      const auto api = b.dir + "/" + now->project.dirs.api + "/";
      if (!b.has_code() || std::none_of(host.written().begin(), host.written().end(), [&](const std::string& f) { return f.starts_with(api); })) continue;
      out.api += (out.api.empty() ? "" : ", ") + b.id;
      if (!frozen.contains(b.id) && !desk.cfg.auto_approve) continue;
      if (auto h = analysis::block_api_hash(files, b.id); !h.empty()) (void)project::StateStore(desk.root).freeze_api(b.id, h);
    }
  }
  auto in = json::parse(res.terminal_input.empty() ? "{}" : res.terminal_input, nullptr, false);
  if (res.outcome == "cancelled") {
    out.status = "cancelled";
  } else if (res.terminal_tool == "report" && in.is_object()) {
    out.status = sget(in, "status");
    out.cause = sget(in, "cause");
    out.fix = sget(in, "fix");
    out.left = read_left(in);
    if (out.status == "needs_contract_change") {
      for (const auto& l : base::split(edit::normalize_block_proposal(sget(in, "proposal"), ""), '\n')) {
        if (!base::trim(l).empty()) out.proposal.push_back(l);
      }
    }
  } else {
    out.status = "unfinished";  // a limit: what it wrote is in place
    out.cause = res.outcome + (res.error.empty() ? "" : ": " + res.error);
    // No model answered (a quota, no client, a key): a second session would end the same way.
    if (res.outcome == "error" || res.steps == 0) out.status = "unavailable";
  }
  return out;
}

// A file of a block as it is listed: its text where there is room for it, else its name.
struct Listed {
  std::string path;
  std::uintmax_t size = 0;
  bool test = false, code = false;
  [[nodiscard]] std::string name() const { return test ? fmt::format("=== {} (a test, use read_file)\n", path) : fmt::format("=== {} ({} bytes, use read_file)\n", path, size); }
};

std::size_t names_size(const std::vector<Listed>& files) {
  std::size_t n = 0;
  for (const auto& f : files) n += f.name().size();
  return n;
}

// The blocks of `scope` and those around them: cards, then the text of their files, `first` before the others. `max` bytes in all: an MCP
// client shows no more of a turn, and what goes then is the middle, the code. So around the scope a block is a line where the cards or the
// names of the files would take that room (docs/adr/0100).
std::string builder_context(Desk& desk, const project::Schema& s, const std::vector<std::string>& scope, std::size_t max, const std::set<std::string>& first = {}) {
  std::vector<std::string> ids;
  for (const auto& b : s.blocks) {
    if (b.has_code() && !b.external()) ids.push_back(b.id);
  }
  ids = build::dependency_order(s, std::move(ids));
  std::stable_partition(ids.begin(), ids.end(), [&](const std::string& id) { return !project::is_style_block(s.project, *s.find(id), desk.root); });
  std::set<std::string> shown;
  const auto links = s.links();
  for (const auto& id : ids) {
    if (project::in_scope(scope, id)) shown.insert(id);
  }
  for (const auto& l : links) {  // and what they call or what calls them
    if (project::in_scope(scope, l.src_block)) shown.insert(l.dst_block);
    if (project::in_scope(scope, l.dst_block)) shown.insert(l.src_block);
  }
  std::vector<Listed> own_files, files_around;
  std::string blocks_around;  // a line for the files of each
  std::size_t cards_around = 0;
  const auto tests = analysis::collect_code_files(s);
  for (const auto& id : ids) {
    if (!shown.contains(id)) continue;
    const auto& b = *s.find(id);
    const bool own = project::in_scope(scope, id);
    std::vector<Listed> files;
    for (const auto& f : project::flat_block_files(s, b)) {
      std::error_code ec;
      files.push_back({base::rel_str(desk.root, f), fs::file_size(f, ec), false, project::is_code_file(f) || project::is_page_file(f)});
    }
    for (const auto& f : tests) {
      if (f.block == id && f.role == "test") files.push_back({f.path, 0, true, false});
    }
    if (!own) {
      cards_around += analysis::card_text_without_comments(b).size();
      blocks_around += fmt::format("=== {}/ ({} files, use list_dir)\n", b.dir, files.size());
    }
    auto& all = own ? own_files : files_around;
    all.insert(all.end(), files.begin(), files.end());
  }
  std::ranges::stable_partition(own_files, [&](const Listed& f) { return first.contains(f.path); });
  std::string out = "idea " + s.project.idea.value + "\n";
  if (auto pins = project::pinned_section("", project::pins_for(s, "")); !pins.empty()) out += pins;
  out += "--- cards (a block comes after the blocks it uses)\n";
  for (const auto& id : ids) {
    if (!shown.contains(id)) continue;
    const auto& b = *s.find(id);
    const bool own = project::in_scope(scope, id);
    if (!own && cards_around > max / 3) {
      out += fmt::format("@block {}: {} (not yours to change, its card is {})\n", id, b.purpose.value, b.file);
      continue;
    }
    out += analysis::card_text_without_comments(b);
    if (!own) out += "(not yours to change)\n";
    if (auto pins = project::pinned_section(id, project::pins_for(s, id)); !pins.empty() && own) out += pins;
    out += "\n";
  }
  out += "--- files\n";
  if (names_size(files_around) > max / 6) files_around.clear();
  else blocks_around.clear();
  const auto said = out.size() + names_size(own_files) + names_size(files_around) + blocks_around.size();
  std::size_t budget = max > said ? max - said : 0;
  for (const auto* files : {&own_files, &files_around}) {
    for (const auto& f : *files) {
      if (!f.code || f.size + 200 > budget) {
        out += f.name();
        continue;
      }
      auto text = base::read_file(desk.root / f.path).value_or("");
      budget -= std::min<std::size_t>(budget, text.size() + 200);
      out += fmt::format("=== {}\n{}{}", f.path, text, text.ends_with("\n") ? "" : "\n");
    }
  }
  return out + blocks_around;
}

}  // namespace

Verdict judge(Desk& desk, const build::TestRun& run, const build::Baseline& before, const std::vector<std::string>& scope,
              const std::set<std::string>& changed, const std::set<std::string>& api_changed, bool build_ticket) {
  Verdict v;
  v.checked = true;
  v.run = run;
  auto s = desk.schema();
  if (!s) {
    v.open.push_back(s.error().str());
    return v;
  }
  auto mine = [&](const std::string& block) { return block.empty() || project::in_scope(scope, block); };
  std::set<std::string> said;
  if (!run.cut.empty() && !before.cut.empty()) {
    if (build_ticket) v.open.push_back(fmt::format("the {} not end: {}\n{}", run.build_ok ? "tests do" : "build does", run.cut, shorten(run.text, 600)));
    else v.unchecked = fmt::format("the {} did not end ({}), before the ticket neither", run.build_ok ? "tests" : "build", run.cut);
  } else if (run.cut.empty() && !run.build_ok && run.broken.empty()) {
    v.open.push_back("the project does not build: " + shorten(run.build_summary, 600));
    said.insert("");
  }
  for (const auto& b : run.broken) {
    said.insert(b);
    (mine(b) ? v.open : v.before).push_back(b + " does not build" + (mine(b) ? "" : " (outside the scope of the ticket)"));
  }
  std::set<std::string> news;
  for (const auto& r : build::regressions(*s, before, run)) {
    news.insert(r.text);
    if (!said.contains(r.block)) v.open.push_back(r.text);
  }
  for (const auto& t : run.blocks) {
    for (const auto& f : t.failures) {
      const auto line = build::failure_line(t.block, f);
      if (!news.contains(line)) v.before.push_back(line + " (not whole before the ticket)");
    }
  }
  if (run.build_ok && !run.ok && run.cut.empty() && run.blocks.empty() && news.empty()) v.before.push_back("the project's tests fail, as before the ticket");
  std::lock_guard lk(desk.mu);
  for (const auto& d : desk.idx->snapshot().drift) {
    if (d.code == "D11" && d.severity == "E") {  // what a page loads in vain: new = this ticket's, wherever the page is (docs/adr/0086)
      const bool fresh = !before.pages.contains(d.block + ": " + d.message);
      if (fresh || (scope.empty() && (build_ticket || changed.contains(d.block)))) {
        v.open.push_back(fmt::format("{}: {} ({}:{})", d.block, d.message, d.file, d.line));
      } else {
        v.before.push_back(fmt::format("{}: {} (as before the ticket)", d.block, d.message));
      }
      continue;
    }
    if (d.block.empty() || !mine(d.block)) continue;
    const bool dead_call = d.code == "D10" && (build_ticket || changed.contains(d.block));
    const bool behind_card = d.code == "D04" && d.severity == "E" && api_changed.contains(d.block);
    if (dead_call || behind_card) v.open.push_back(fmt::format("{} ({}:{})", d.block + ": " + d.message, d.file, d.line));
  }
  return v;
}

std::set<std::string> page_faults(Desk& desk) {
  std::lock_guard lk(desk.mu);
  std::set<std::string> out;
  for (const auto& d : desk.idx->snapshot().drift) {
    if (d.code == "D11" && d.severity == "E") out.insert(d.block + ": " + d.message);
  }
  return out;
}

std::optional<std::string> one_session(Desk& desk, const project::Schema& s, const std::vector<std::string>& blocks) {
  if (desk.cfg.one_session_blocks <= 0 || !project::flat_blocks(s.project)) return std::nullopt;
  if (auto team = project::load_team(desk.root); team && team->has_value()) return std::nullopt;
  std::set<std::string> ids, pinned;
  for (const auto& b : s.blocks) {
    if (!b.has_code() || !project::in_scope(blocks, b.id)) continue;
    if (b.external()) return std::nullopt;
    pinned.insert(desk.cfg.pin(b.id, "worker").tier);
    for (const auto& sp : project::pins_for(s, b.id)) {
      if (!sp.pin.tool.empty()) return std::nullopt;
    }
    ids.insert(b.id);
  }
  if (ids.empty() || ids.size() > static_cast<std::size_t>(desk.cfg.one_session_blocks) || pinned.size() > 1) return std::nullopt;
  constexpr std::uintmax_t kMaxCode = 200 * 1024;
  std::uintmax_t code = 0;
  std::error_code ec;
  for (const auto& f : analysis::collect_code_files(s)) {
    if (ids.contains(f.block) && f.role != "test" && f.role != "mock") code += fs::file_size(desk.root / f.path, ec);
  }
  if (code > kMaxCode) return std::nullopt;
  return pinned.begin()->empty() ? desk.tier_for("builder", desk.tier_for("worker", "medium")) : *pinned.begin();
}

LeafOutcome run_builder(Desk& desk, const std::string& tid, const std::string& task, const std::vector<std::string>& scope,
                        const std::string& tier, int attempt, const std::string& history, bool new_program,
                        const LeafToolHost::ApproveNow& approve_now, const std::vector<std::string>& keep) {
  auto s = desk.schema();
  if (!s) {
    LeafOutcome out;
    out.status = "failed";
    out.cause = s.error().str();
    return out;
  }
  AgentSpec spec;
  spec.role = Role::Worker;
  spec.role_name = "builder";
  spec.block = "root";
  spec.ticket = tid;
  spec.tier = tier;
  spec.attempt = attempt;
  spec.system_text = desk.prompt("builder", {});
  bool bug = false;
  if (!tid.empty()) {
    if (auto t = desk.tickets.load(tid)) {
      spec.task_text += project::path_view(*t, "root") + "\n";
      bug = t->kind.value == "bug";
    }
  }
  spec.task_text += "--- task\n" + task + "\n";
  if (!scope.empty()) spec.task_text += fmt::format("Only files of these blocks may change: {}.\n", base::join(scope, ", "));
  spec.task_text += "--- last build/test\n" + desk.last_tests("");
  if (!history.empty()) spec.task_text += "--- earlier sessions of this work (their files are in place; go on from there)\n" + history;
  const auto said = spec.system_text.size() + spec.task_text.size();
  const std::size_t room = desk.cfg.mcp() ? kTurn : 240 * 1024;
  spec.context_text = builder_context(desk, *s, scope, said + 8 * 1024 < room ? room - said : 8 * 1024);
  spec.max_steps = desk.cfg.max_steps_repair;
  spec.max_tokens = desk.cfg.max_tokens_per_run * 6;  // all blocks in one run instead of a run per block
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  const auto frozen = frozen_set(desk.root);
  auto sandbox = Sandbox::project_wide(*s, scope, {}, frozen, desk.cfg.auto_approve);
  sandbox.keep(keep);
  LeafToolHost host(std::move(sandbox), Role::Worker, *desk.tests, {});
  if (approve_now) host.set_approve_now(approve_now);
  if (new_program && !desk.cfg.test_command.empty()) host.want_whole_test();
  if (bug) host.want_whole_repair();
  return run_wide(desk, spec, host, frozen);
}

LeafOutcome run_repair(Desk& desk, const std::string& tid, const Verdict& v, const std::vector<std::string>& scope,
                       const std::string& tier, int attempt, const std::string& why,
                       const std::vector<std::string>& missing, const std::string& history,
                       const LeafToolHost::ApproveNow& approve_now, const std::vector<std::string>& keep) {
  LeafOutcome out;
  out.status = "failed";
  out.tier = tier;
  out.attempts = attempt;
  auto s = desk.schema();
  if (!s) {
    out.cause = s.error().str();
    return out;
  }
  const auto& dirs = s->project.dirs;
  // Tests of the testers are theirs, but one that does not compile holds the whole build.
  std::set<std::string> broken_tests;
  for (const auto& line : v.run.errors) {
    auto file = line.substr(0, line.find(':'));
    std::error_code ec;
    if (!base::contains("/" + file, "/" + dirs.tests + "/") || !fs::is_regular_file(desk.root / file, ec)) continue;
    const auto owner = std::find_if(s->blocks.begin(), s->blocks.end(), [&](const project::Block& b) { return b.has_code() && file.starts_with(b.dir + "/"); });
    if (scope.empty() || (owner != s->blocks.end() && project::in_scope(scope, owner->id))) broken_tests.insert(file);
  }
  const auto frozen = frozen_set(desk.root);
  AgentSpec spec;
  spec.role = Role::Worker;
  spec.role_name = "repair";
  spec.block = "root";
  spec.ticket = tid;
  spec.tier = tier;
  spec.attempt = attempt;
  const bool files_only = project::flat_blocks(s->project);
  spec.system_text = desk.prompt("repair", {{"path_example", project::in_own_folders(files_only ? "blocks/gallery/gallery.js" : "blocks/physics/impl/physics.cpp", dirs)},
                                       {"layout_rule", project::in_own_folders(files_only
        ? "the files of a block lie\n  right in its folder, the fn lines of its card are their public functions, and every other block calls these and nothing\n"
          "  else of it. Where two blocks disagree, the card says who is right. A copy of another block's function goes away: call it."
        : "api/<name>.hpp declares the fn lines of its card,\n  impl/ defines them, every other block includes that header by its file name "
          "and calls the block through it. Where two\n  blocks disagree, the card says who is right. A declaration repeated by hand in "
          "another block, a \"__has_include\" guess or a\n  copy of a type goes away: include the header.", dirs)},
                                       {"api_rule", files_only ? std::string() : "- " + dirs.api + "/ of a block: " + std::string(desk.cfg.auto_approve || frozen.empty()
                                                        ? "it declares the fn lines of its card, in the types the code uses; bring it in line with the card."
                                                        : "a missing header is yours to create from the card; a frozen one (" +
                                                              base::join(std::vector<std::string>(frozen.begin(), frozen.end()), ", ") +
                                                              ") keeps its declarations, only values of constants change and new constexpr constants come.") + "\n"}});
  std::string task;
  if (auto t = desk.tickets.load(tid)) task += project::path_view(*t, "root") + "\n";
  task += "--- why you are asked\n" + why + "\n--- what is wrong\n" + base::join(v.open, "\n") + "\n";
  if (!v.run.errors.empty()) task += "--- errors of the build by block\n" + build::errors_by_block(*s, v.run, 48);
  if (!missing.empty()) task += "--- headers that are missing and that the program could not write from the card\n" + base::join(missing, "\n") + "\n";
  if (!scope.empty()) task += fmt::format("The human limited this ticket to {}: only files of these blocks may change.\n", base::join(scope, ", "));
  if (!history.empty()) task += "--- earlier sessions of this repair (their files are in place)\n" + history;
  spec.task_text = task;
  const auto said = spec.system_text.size() + task.size();
  spec.context_text = repair_context(*s, v, said + 8 * 1024 < kTurn ? kTurn - said : 8 * 1024);
  spec.max_steps = desk.cfg.max_steps_repair;
  spec.max_tokens = desk.cfg.max_tokens_per_run * 3;  // several blocks in one run instead of a run per block
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  auto sandbox = Sandbox::project_wide(*s, scope, {broken_tests.begin(), broken_tests.end()}, frozen, desk.cfg.auto_approve);
  auto kept = keep;
  std::erase_if(kept, [&](const std::string& f) { return broken_tests.contains(f); });
  sandbox.keep(kept);
  LeafToolHost host(std::move(sandbox), Role::Worker, *desk.tests, {});
  if (approve_now) host.set_approve_now(approve_now);
  out = run_wide(desk, spec, host, frozen);
  if (out.status == "unfinished") out.status = "failed";
  return out;
}

LeafOutcome run_repair_tester(Desk& desk, const std::string& tid, const RepairLook& look) {
  auto s = desk.schema();
  if (!s) {
    LeafOutcome out;
    out.status = "unavailable";
    out.cause = s.error().str();
    return out;
  }
  std::vector<std::string> own, imported, folders;
  for (const auto& id : look.blocks) {
    const auto* b = s->find(id);
    if (b == nullptr) continue;
    (b->external() ? imported : own).push_back(id);
    if (!b->external()) folders.push_back(b->dir + "/" + s->project.dirs.tests + "/unit/");
  }
  std::string where = folders.empty() ? std::string() : "new files in " + base::join(folders, " or ") + " ({{worker_test_hint}})";
  if (!imported.empty() && !desk.cfg.test_dir.empty()) {
    std::error_code ec;
    fs::create_directories(desk.root / desk.cfg.test_dir, ec);
    where += std::string(where.empty() ? "" : "; for the others ") + "new files in " + desk.cfg.test_dir + "/, written as the tests there are";
  }
  if (!look.tests) where = "here none, for no command of this project runs tests. Follow each way in the code with your eyes instead, to its end";
  AgentSpec spec;
  spec.role = Role::Tester;
  spec.role_name = "tester";
  spec.block = look.blocks.size() == 1 ? look.blocks.front() : "root";
  spec.ticket = tid;
  spec.tier = look.tier;
  spec.attempt = look.no;
  spec.system_text = desk.prompt("tester_repair", {{"where_tests", where}});
  if (auto t = desk.tickets.load(tid)) spec.task_text = project::path_view(*t, spec.block) + "\n";
  spec.task_text += "--- the repair, in the words of its author\n" + look.said + "--- what it changed\n" + look.diff;
  if (!look.earlier.empty()) spec.task_text += "--- looks at this repair before yours\n" + look.earlier;
  spec.task_text += "--- last build/test\n" + desk.last_tests(spec.block == "root" ? "" : spec.block);
  const auto said = spec.system_text.size() + spec.task_text.size();
  const std::size_t room = desk.cfg.mcp() ? kTurn : 240 * 1024;
  const auto left = [&] { return said + spec.context_text.size() + 8 * 1024 < room ? room - said - spec.context_text.size() : 8 * 1024; };
  for (const auto& id : imported) {
    if (id == imported.front() || spec.context_text.size() < left()) spec.context_text += context_for(desk, Role::Tester, id) + "\n";
    else spec.context_text += "=== " + id + ": " + base::join(s->find(id)->file_list(), " ") + " (use read_file)\n";
  }
  if (!imported.empty() && look.tests) spec.context_text += project_tests_note(desk);
  if (!own.empty()) spec.context_text += builder_context(desk, *s, own, left(), {look.changed.begin(), look.changed.end()});
  spec.max_steps = std::max(desk.cfg.max_steps_tester, desk.cfg.max_steps_worker);
  spec.max_tokens = desk.cfg.max_tokens_per_run * 3;  // it reads what several blocks do
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  auto sandbox = Sandbox::tests_only(*s, look.tests ? look.blocks : std::vector<std::string>{}, desk.cfg.test_dir);
  sandbox.keep(look.keep);
  LeafToolHost host(std::move(sandbox), Role::Tester, *desk.tests, look.blocks);
  auto out = run_wide(desk, spec, host, {});
  out.test_text = host.last_test_text();
  return out;
}

}  // namespace kk::agents
