#include "kk/agents/router.hpp"
#include "kk/analysis/cmake.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/config.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/roles.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

// The files other blocks read as the contract: headers, or every file of a language without them (ADR 0051).
bool is_header(std::string_view p) { return project::is_contract_file(std::filesystem::path(p)); }

// Files of a block: the files line of imported blocks, or what is in its own folder.
std::vector<std::string> files_of(const fs::path& root, const project::Schema& schema, const project::Block& b) {
  if (b.external()) return b.file_list();
  std::vector<std::string> out;
  if (project::flat_block(schema.project, b)) {  // right in the folder (docs/adr/0086)
    for (const auto& f : project::flat_block_files(schema, b, true)) out.push_back(base::rel_str(root, f));
    return out;
  }
  std::error_code ec;
  const auto& dirs = schema.project.dirs;
  for (const auto& sub : {dirs.api, dirs.impl, dirs.tests}) {
    auto d = root / b.dir / sub;
    if (!fs::is_directory(d, ec)) continue;
    for (auto it = fs::recursive_directory_iterator(d, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (it->is_regular_file(ec) && it->path().filename() != ".gitkeep") out.push_back(base::rel_str(root, it->path()));
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

// Where the api of a block is: its headers (imported), its api/ folder, or its files where these are their own interface.
std::string api_of(const fs::path& root, const project::Schema& schema, const project::Block& b) {
  if (!b.external() && project::flat_block(schema.project, b)) {
    std::vector<std::string> files;
    for (const auto& f : project::flat_block_files(schema, b)) {
      if (project::is_code_file(f) || project::is_page_file(f)) files.push_back(base::rel_str(root, f));
    }
    return files.empty() ? b.dir + "/" : base::join(files, " ");
  }
  if (!b.external()) return b.dir + "/" + schema.project.dirs.api + "/";
  std::vector<std::string> h;
  for (const auto& f : b.file_list()) {
    if (is_header(f)) h.push_back(f);
  }
  return h.empty() ? std::string("(no header)") : base::join(h, " ");  // e.g. only C sources or data
}

std::string list_lines(const std::vector<std::string>& items, std::size_t max, std::string_view indent = "  ") {
  std::string out;
  for (std::size_t i = 0; i < items.size() && i < max; ++i) out += fmt::format("{}{}\n", indent, items[i]);
  if (items.size() > max) out += fmt::format("{}... {} more\n", indent, items.size() - max);
  return out;
}

// What it answers; where it fails, why.
std::string git(const fs::path& root, std::vector<std::string> args, bool* ok = nullptr) {
  base::RunOptions o;
  o.argv = {"git", "-c", "core.quotePath=false", "-C", root.string()};
  o.argv.insert(o.argv.end(), args.begin(), args.end());
  o.cwd = root;
  o.timeout = std::chrono::seconds(30);
  o.errors_apart = true;  // what git says to its user is no part of the answer
  const auto r = base::run(o);
  const bool good = r && r->ok();
  if (ok != nullptr) *ok = good;
  return !r ? std::string() : good ? r->output : r->complaint();
}

// What git status --porcelain -z says: "XY name" with a zero behind it, and behind a renamed file the name it had, which is left out.
// Without -z a name with a blank or with letters that are not ASCII stands in quotes.
std::vector<std::pair<std::string, std::string>> changes_of(std::string_view status) {
  std::vector<std::pair<std::string, std::string>> out;
  for (bool was = false; !status.empty();) {
    const auto one = status.substr(0, status.find('\0'));
    status.remove_prefix(std::min(one.size() + 1, status.size()));
    if (std::exchange(was, false) || one.size() < 4) continue;
    out.emplace_back(base::trim(one.substr(0, 2)), one.substr(3));
    was = one.substr(0, 2).find_first_of("RC") != std::string_view::npos;
  }
  return out;
}

// Who builds or designs needs numbers, who looks, tests or searches what is known already.
std::string task_lines(std::string_view task, bool makes) {
  const auto head = fmt::format("Task: {}\n", task.empty() ? std::string("[fill: what to build or fix, and why — one paragraph]") : std::string(task));
  if (!makes) {
    return head + "Facts: [fill: what you found or tried already (files, lines, causes); a bug: the symptom word for word and how it is reached; "
                  "tests and pictures: what good looks like, in numbers]\n";
  }
  return head +
         "Spec: [fill: concrete numbers and behaviour — sizes, colours, timings, limits, edge cases; what good looks like, "
         "what to avoid; the facts you already found (files, lines, causes). Visual work: sizes in px, colours as RGB, "
         "durations in ms, easing, counts, positions, font size and weight]\n";
}

std::string rule_lines(const project::Schema& schema) {
  if (schema.project.rules.empty()) return {};
  std::vector<std::string> rules;
  for (const auto& r : schema.project.rules) rules.push_back("- " + r.text);
  return "Project rules:\n" + list_lines(rules, 8);
}

// Roles (docs/adr/0126).
std::string order_head(const project::Role& who, const std::string& what) {
  return fmt::format("# Brief for a subagent: {} — {}\n", who.name, what) +
         "For the chat that hands it over: fill every [fill] line, the subagent knows only this text. Delete this line.\n\n" +
         project::role_text(who) + "\n";
}

constexpr std::string_view kReport = "Report: files changed, test results, bugs noted, what you could not do, open questions — a few lines.\n";

// A role of the project may forget to say what its subagent gives back.
bool says_what_to_give(const project::Role& who) { return who.file.empty() || base::contains(who.text, "Give back"); }

std::string the_roles(const fs::path& root) {
  const auto roles = project::roles_of(root);
  std::string out = "Roles for subagents. kk_brief(role, block, task) gives the whole order: fill its [fill] lines and hand it to a subagent of yours, on the model "
                    "you choose. A small task needs no subagent.\n";
  for (const auto& r : roles.all) {
    out += fmt::format("  {} — {}", r.name, r.what);
    if (!r.file.empty()) out += fmt::format(" (of this project{}: {})", r.base.empty() ? std::string() : ", stands on " + r.base, r.file);
    out += "\n";
  }
  if (!roles.problems.empty()) out += "No role, repair the file:\n" + list_lines(roles.problems, 20);
  out += "A role of your own: .karkas/roles/<name>.md, on top of one of these:\n"
         "---\nfor: checks every sum of money\nbase: tester\n---\nMoney is counted in whole cents. A float in a sum is a fault.\n";
  return out;
}

// The order of a role on a group (`g`) or on the whole project (none).
Result<std::string> wide_order(const project::Schema& schema, const project::Role& who, const project::Block* g, std::string_view task) {
  std::vector<std::string> parts;
  std::vector<std::string> names;
  for (const auto* c : schema.children(g != nullptr ? g->id : "")) {
    names.push_back(c->id);
    parts.push_back(c->purpose.value.empty() ? c->id : fmt::format("{} — {}", c->id, c->purpose.value));
  }
  if (who.edits == "block" || who.edits == "tests") {
    if (names.size() > 8) names.resize(8);
    const auto ones = names.empty() ? std::string() : " (" + base::join(names, ", ") + ")";
    const auto own = who.file.empty() ? std::string() : fmt::format(". With \"edits: none\" or \"edits: cards\" in {}: it may have a group or the project", who.file);
    return g != nullptr ? kk::fail("brief", fmt::format("{} is a group: a {} works on one of its blocks{}{}", g->id, who.name, ones, own))
                        : kk::fail("brief", fmt::format("a {} works on one block: name it{}{}", who.name, ones, own));
  }
  std::string out = order_head(who, g != nullptr ? "group " + g->id : "the project " + schema.project.name) + task_lines(task, who.edits == "cards");
  out += "Done when: [fill: observable checks]\n\n";
  if (g != nullptr) out += fmt::format("Group: {} — {}\n", g->id, g->purpose.value);
  else if (!schema.project.idea.value.empty()) out += "The project: " + schema.project.idea.value + "\n";
  out += parts.empty() ? std::string("It has no blocks yet.\n") : "Its blocks (kk_view shows one with what is in it):\n" + list_lines(parts, 40);
  out += rule_lines(schema);
  out += "Only this task: another bug you notice is not repaired. Record it with kk_note_bug and name it at the end.\n";
  if (!says_what_to_give(who)) out += kReport;
  return out;
}

}  // namespace

Result<std::string> make_brief(const fs::path& root, const project::Schema& schema, const project::Config& cfg,
                                   const analysis::Snapshot& snap, const std::vector<analysis::RunRow>& runs, std::string_view block,
                                   std::string_view task, std::string_view role) {
  if (block.empty() && role.empty()) return the_roles(root);
  if (role.empty() && cfg.tool()) role = "worker";  // no tier with a prompt of its own: the order is all a subagent has
  std::optional<project::Role> who;
  if (!role.empty()) {
    auto r = project::role_named(root, role);
    if (!r) return std::unexpected(r.error());
    who = std::move(*r);
  }
  const bool whole_project = block.empty() || block == "root";
  const auto* b = whole_project ? nullptr : schema.find(block);
  if (b == nullptr && !whole_project) return kk::fail("brief", fmt::format("no block {}", block));
  if (who && (b == nullptr || !b->has_code())) return wide_order(schema, *who, b, task);
  if (b == nullptr || !b->has_code()) return kk::fail("brief", fmt::format("{} is a group: brief one of its leaves", block));
  std::string out;
  if (who) {
    out += order_head(*who, "block " + b->id);
  } else {
    auto model = model_for(cfg, schema, snap, runs, block, "worker");
    out += model && !model->subagent.empty() ? fmt::format("# Brief for {} ({}) — block {}\n", model->subagent, model->claude_model, b->id)
                                             : fmt::format("# Brief — block {}\n", b->id);
    out += "Fill every [fill] line before you hand it over: the subagent knows only this text.\n\n";
  }
  const bool builds = !who || who->edits == "block";
  out += task_lines(task, builds || who->edits == "cards");
  out += builds ? "Done when: [fill: observable checks] — and every guarantee below holds, the tests pass.\n\n" : "Done when: [fill: observable checks]\n\n";

  out += fmt::format("Block: {} ({}, thread {}{}) — {}\n", b->id, b->kind_name(), b->thread.value.empty() ? "main" : b->thread.value,
                     b->est.value.empty() ? "" : ", est " + b->est.value, b->purpose.value);
  auto files = files_of(root, schema, *b);
  out += builds ? "Files you change:\n" : "Files of the block:\n";
  out += files.empty() ? (b->external() ? "  (listed in the card, not written yet)\n" : project::flat_block(schema.project, *b) ? fmt::format("  {}/ (not written yet), its tests in {}/{}/unit/\n", b->dir, b->dir, schema.project.dirs.tests)
                                                                                                       : fmt::format("  {}/{}/ {}/ {}/contract/\n", b->dir, schema.project.dirs.api, schema.project.dirs.impl, schema.project.dirs.tests))
                       : list_lines(files, 12);
  const auto tests_in = fmt::format("{}/{}/", b->dir, schema.project.dirs.tests);
  if (who && (builds || who->edits == "tests") && !b->external() && !files.empty() && std::ranges::none_of(files, [&](const std::string& f) { return f.starts_with(tests_in); })) {
    out += fmt::format("Its tests go to {}{}/\n", tests_in, project::flat_block(schema.project, *b) ? "unit" : "contract");
  }
  std::vector<std::string> contract;
  for (const auto& p : b->ports) contract.push_back(project::format_port(p));
  if (!contract.empty()) out += "Contract:\n" + list_lines(contract, 24);
  if (!b->invs.empty()) {
    std::vector<std::string> inv;
    for (const auto& i : b->invs) inv.push_back("- " + i.text);
    out += (builds ? "Guarantees (one test each, written before the code):\n" : "Guarantees:\n") + list_lines(inv, 12);
  } else {
    out += "Guarantees: none in the card yet — the checks of \"Done when\" are the contract.\n";
  }
  // Formulas (docs/adr/0095).
  std::vector<std::string> gives;
  for (const auto& g : b->gives) {
    if (!g.inner) gives.push_back(g.ref() + " " + g.claim.str());
  }
  if (!gives.empty()) out += "What its parts guarantee to others — a change that ends one of these goes into the report; kk_spec_mark says of the others that they still hold:\n" + list_lines(gives, 16);
  // Pins (docs/adr/0059): the standing instructions of the people responsible for this block.
  if (auto pins = project::pins_for(schema, b->id); !pins.empty()) {
    std::vector<std::string> lines;
    for (const auto& p : pins) {
      lines.push_back(fmt::format("- {}{}", p.pin.text, p.block == b->id ? std::string() : " (pinned on " + (p.block.empty() ? std::string("the project") : p.block) + ")"));
    }
    out += "Pinned — follow always (they win over your own taste, not over the contract):\n" + list_lines(lines, 12);
  }

  // What it may use: the api of the blocks its card links to.
  std::vector<std::string> order;
  std::map<std::string, std::vector<std::string>> uses;
  auto add = [&](const std::string& id, const std::string& what) {
    if (!uses.contains(id)) order.push_back(id);
    auto& v = uses[id];
    if (!what.empty() && std::find(v.begin(), v.end(), what) == v.end()) v.push_back(what);
  };
  for (const auto& c : b->calls) {
    const auto* t = schema.find(c.target.block);
    const auto* p = t != nullptr ? t->port(c.target.port) : nullptr;
    std::string sig = p != nullptr ? p->signature() : std::string();
    auto paren = sig.find('(');
    add(c.target.block, paren == std::string::npos ? c.target.port : c.target.port + sig.substr(paren));
  }
  for (const auto& p : b->ports) {
    if (p.from) add(p.from->block, fmt::format("out {} {}", p.from->port, p.type));
  }
  for (const auto& u : b->uses) add(u.target, "its types");
  if (!order.empty()) {
    out += project::flat_block(schema.project, *b) ? "You may use (only the functions named here):\n" : "You may use (only through these headers):\n";
    for (const auto& id : order) {
      const auto* t = schema.find(id);
      auto& v = uses[id];
      std::vector<std::string> head(v.begin(), v.begin() + static_cast<long>(std::min<std::size_t>(v.size(), 6)));
      out += fmt::format("  {} [{}]: {}{}\n", id, t != nullptr ? api_of(root, schema, *t) : "?", base::join(head, "; "),
                         v.size() > 6 ? fmt::format(" +{}", v.size() - 6) : "");
    }
  }

  auto st = project::StateStore(root).load();
  bool frozen = st && st->frozen_api.contains(b->id) && (b->external() || !project::flat_block(schema.project, *b));
  const bool designs = who && who->edits == "cards";  // it changes the cards and builds nothing
  if (!designs) {
    out += "Do not touch: files of other blocks, the cards (block.ksl)";
    out += frozen ? ", this block's frozen api" : "";
    out += ". A new block, link, port or function is a schema change: stop and report it instead.\n";
  }
  out += rule_lines(schema);
  std::string tests = analysis::has_own_cmake(root)
                          ? (cfg.test_command.empty() ? std::string("the project's own build and ctest")
                                                      : "the project's own build, then `" + cfg.test_command + "`")
                          : project::flat_block(schema.project, *b) ? "the block's tests" : "the block's contract tests";
  if (!designs) out += fmt::format("Build and test: kk_run_tests {} ({}); kk_check must show 0 errors.\n", b->id, tests);
  if (builds) out += "Visual result (drawing, effects, fonts, layout): render a preview image (the project's code, or a faithful "
         "mock-up of the same drawing), look at it, improve it, and give its path in the report — the work is accepted by "
         "that image.\n";
  out += "Only this task: another bug (another symptom, another cause) you notice is not fixed — record it with kk_note_bug and list it in "
         "the report. The same symptom, or the same cause by another way, belongs to the bug of this task.\n";
  if (!who || !says_what_to_give(*who)) out += kReport;
  return out;
}

Result<std::string> make_review(const fs::path& root, const project::Schema& schema, const analysis::Snapshot& snap,
                                    std::string_view block) {
  const auto* b = schema.find(block);
  if (b == nullptr) return kk::fail("review", fmt::format("no block {}", block));
  std::string out = fmt::format("@review {}\n", b->id);
  if (!b->invs.empty()) {
    std::vector<std::string> inv;
    for (const auto& i : b->invs) inv.push_back("[ ] " + i.text);
    out += "Guarantees — find each in the code and the tests:\n" + list_lines(inv, 12);
  }
  if (auto pins = project::pins_for(schema, b->id); !pins.empty()) {
    std::vector<std::string> lines;
    for (const auto& p : pins) lines.push_back("[ ] " + p.pin.text);
    out += "Pinned — was each followed:\n" + list_lines(lines, 12);
  }
  auto files = files_of(root, schema, *b);
  std::set<std::string> mine(files.begin(), files.end());
  bool in_git = false;
  git(root, {"rev-parse", "--is-inside-work-tree"}, &in_git);
  const auto status = in_git ? git(root, {"status", "--porcelain", "-z", "--untracked-files=all", "--", "."}, &in_git) : std::string();
  if (!in_git) {
    const auto why = status.empty() ? std::string("not a git repository") : fmt::format("git does not say them ({})", base::truncate_utf8(base::trim(status), 300));
    out += fmt::format("Changes: {} — read the block's files yourself:\n", why) + list_lines(files, 12);
  } else {
    std::vector<std::string> changed;
    std::vector<std::string> outside;
    // The project may be a folder of a larger repository: paths come relative to its top.
    auto prefix = std::string(base::trim(git(root, {"rev-parse", "--show-prefix"})));
    for (auto& [code, path] : changes_of(status)) {
      if (!prefix.empty() && path.starts_with(prefix)) path = path.substr(prefix.size());
      auto slash = path.find('/');
      bool in_build = slash != std::string::npos && project::is_build_dir(root / path.substr(0, slash));
      if (in_build || path.starts_with(".karkas/") || path.ends_with(".tmp")) continue;
      // Karkas's own deterministic generated files are not unauthorized edits by a worker (UX-05).
      auto is_karkas_gen = [&] {
        if (path == "CMakeLists.txt") {
          auto t = base::read_file(root / path);
          return t && t->starts_with("# karkas-hash: ");
        }
        if (path.starts_with(".claude/agents/karkas-") && path.ends_with(".md")) return true;
        if (path.starts_with(project::in_own_folders("blocks/shared/probe/", schema.project.dirs))) return true;
        return false;
      };
      if (is_karkas_gen()) continue;
      bool own = mine.contains(path) || (!b->external() && path.starts_with(b->dir + "/"));
      changed.push_back(fmt::format("{:<2} {}", code, path));
      if (!own) outside.push_back(path);
    }
    out += changed.empty() ? "Changes: none since the last commit.\n" : "Changes (since the last commit):\n" + list_lines(changed, 20);
    if (!outside.empty()) {
      out += "Outside this block — justify or undo:\n" + list_lines(outside, 12);
    }
    std::vector<std::string> args = {"diff", "--no-color", "--no-ext-diff", "HEAD", "--"};
    for (const auto& f : files) args.push_back(f);
    if (files.empty() && !b->external()) args.push_back(b->dir);
    bool told = true;
    const auto diff = git(root, args, &told);
    if (!told) {  // before the first commit
      const auto why = base::split(diff, '\n');
      out += fmt::format("Diff of the block's files: git gives none ({})\n", why.empty() ? std::string("no answer") : base::truncate_utf8(why.front(), 300));
    } else if (!diff.empty()) {
      const std::size_t max = 200;
      const auto lines = static_cast<std::size_t>(std::ranges::count(diff, '\n')) + (diff.ends_with('\n') ? 0 : 1);
      std::size_t end = 0;
      for (std::size_t i = 0; i < std::min(lines, max); ++i) end = std::min(diff.find('\n', end), diff.size() - 1) + 1;
      out += "Diff of the block's files:\n" + diff.substr(0, end);  // as it is: the blanks at the start of a line are of the code
      if (!out.ends_with('\n')) out += '\n';
      if (lines > max) out += fmt::format("... {} more lines (git diff HEAD -- <file>)\n", lines - max);
    }
  }
  auto issues = project::check_schema(schema);
  auto drift = guarantees::check_code(schema);
  issues.insert(issues.end(), drift.begin(), drift.end());
  std::vector<std::string> own_issues;
  for (const auto& i : issues) {
    if (project::Schema::is_under(b->id, i.block)) own_issues.push_back(i.str());
  }
  out += own_issues.empty() ? "Issues of the block: none.\n" : "Issues of the block:\n" + list_lines(own_issues, 10);
  if (const auto* row = snap.block(b->id)) {
    out += fmt::format("Tests: status {}{} — run kk_run_tests {} if nothing ran since the change.\n", row->status,
                       row->failed_tests > 0 ? fmt::format(", {} failing", row->failed_tests) : "", b->id);
  }
  out += "Visual work: open the preview image named in the report and judge it against the spec yourself.\n";
  out += "Accept only if every guarantee holds, only the block's files changed (or the rest is justified), ";
  out += project::flat_block(schema.project, *b) && !b->external() ? "the fn lines of the card are its public functions " : "no frozen api changed ";
  out += "and the tests pass; otherwise send it back with concrete corrections.\n";
  return out;
}

}  // namespace kk::agents
