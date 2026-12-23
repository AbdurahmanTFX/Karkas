#include "kk/agents/designer.hpp"

#include <chrono>
#include <filesystem>
#include <fmt/format.h>
#include <functional>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/design_tools.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/whole.hpp"
#include "kk/agents/worker.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/screenshot.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

namespace {

struct DesignLook {
  std::string status;  // ok | defects | unseen | failed | nothing | cancelled
  std::string summary, cause, tier;
  std::vector<DesignDefect> defects;
  models::Tokens tokens;
  double cost = 0;
  int shots = 0;
};
constexpr int kDesignFixes = 2;  // fixes of what the designer found, each followed by another look

fs::path design_dir(const Desk& desk, const std::string& tid) { return desk.root / ".karkas" / "design" / (tid.empty() ? "implement" : tid); }

// One look of the designer at the program: screenshots, and what the picture lacks.
DesignLook run_designer(Desk& desk, const std::string& tid, const std::string& request, int look, const std::string& history) {
  DesignLook out;
  out.status = "failed";
  auto s = desk.schema();
  if (!s) {
    out.cause = s.error().message;
    return out;
  }
  auto target = build::shot_target(*s, desk.cfg);
  if (!target.ok()) {
    out.status = "nothing";
    out.cause = target.why_none;
    return out;
  }
  out.tier = desk.tier_for("designer", "medium");
  if (const auto* t = desk.cfg.tier(out.tier); t != nullptr && t->provider == "karkas_ai") {
    out.status = "unseen";
    out.cause = fmt::format("the model of tier {} answers through Karkas Hub, which carries no pictures", out.tier);
    return out;
  }
  const auto dir = design_dir(desk, tid);
  std::error_code ec;
  if (look == 1) fs::remove_all(dir, ec);  // the screenshots of an earlier run of the ticket are old
  fs::create_directories(dir, ec);
  std::string ctx = "idea " + s->project.idea.value + "\n--- the blocks with code (their files from the project root)\n";
  std::map<std::string, std::vector<std::string>> files;
  for (const auto& f : analysis::collect_code_files(*s)) {
    if (f.role != "test" && f.role != "mock") files[f.block].push_back(f.path);
  }
  for (const auto& b : s->blocks) {
    if (!b.has_code()) continue;
    ctx += fmt::format("{}: {}\n", b.id, b.purpose.value);
    if (auto it = files.find(b.id); it != files.end()) ctx += "  files: " + base::join(it->second, ", ") + "\n";
  }
  AgentSpec spec;
  spec.role = Role::Designer;
  spec.role_name = "designer";
  spec.block = "root";
  spec.ticket = tid;
  spec.tier = out.tier;
  spec.attempt = look;
  spec.system_text = desk.prompt("designer", {});
  spec.context_text = ctx;
  spec.task_text = "--- what was asked\n" + request + "\n--- what you look at\n" + target.shown + "\n";
  if (look > 1) spec.task_text += fmt::format("--- look {}: since your last look\n{}", look, history);
  spec.max_steps = desk.cfg.max_steps_designer;
  spec.max_tokens = desk.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
  DesignToolHost host(*s, std::move(target), dir, fmt::format("{}-", look));
  auto res = desk.run(spec, host);
  out.tokens = res.tokens;
  out.cost = res.cost;
  out.shots = static_cast<int>(host.shots().size());
  if (res.outcome == "cancelled") {
    out.status = "cancelled";
  } else if (const auto& rep = host.report()) {
    out.status = rep->status;
    out.summary = rep->summary;
    out.defects = rep->defects;
    if (rep->status == "failed") out.cause = rep->summary;
  } else {
    out.cause = res.error.empty() ? "the designer ended without a report (" + res.outcome + ")" : res.error;
  }
  return out;
}

// What the designer found goes to the code: the builder of a small project, else the worker of each block.
LeafOutcome fix_design(Desk& desk, const std::string& tid, const std::vector<DesignDefect>& defects,
                       const std::vector<std::string>& limit, int look, const LeafToolHost::ApproveNow& approve_now) {
  LeafOutcome out;
  out.status = "done";
  auto s = desk.schema();
  if (!s) {
    out.status = "failed";
    out.cause = s.error().message;
    return out;
  }
  std::vector<std::string> blocks;
  std::map<std::string, std::string> of_block;
  std::string all;
  for (const auto& d : defects) {
    if (!limit.empty() && !project::in_scope(limit, d.block)) continue;  // the human kept the ticket to other blocks
    const auto line = fmt::format("- {}: {}{}\n", d.block, d.what, d.shot.empty() ? "" : " (seen on " + d.shot + ")");
    if (!of_block.contains(d.block)) blocks.push_back(d.block);
    of_block[d.block] += line;
    all += line;
  }
  if (blocks.empty()) {
    out.status = "failed";
    out.cause = "every defect lies outside the blocks the ticket is limited to";
    return out;
  }
  const std::string head = fmt::format(
      "The designer looked at screenshots of the finished program (look {}) and found these defects of its picture. Correct them in "
      "the code (layout, sizes, colours, text, what is drawn); keep what the program does, and its tests passing.\n",
      look);
  auto add = [&](const LeafOutcome& lo, const std::string& who) {
    out.tokens += lo.tokens;
    out.cost += lo.cost;
    if (!lo.files.empty()) out.files += (out.files.empty() ? "" : ", ") + lo.files;
    const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
    if (!said.empty()) out.fix += (out.fix.empty() ? "" : "; ") + who + ": " + said;
    if (lo.status != "done" && lo.status != "fixed" && (out.status == "done" || lo.status == "cancelled")) {
      out.status = lo.status;
      out.cause = who + ": " + lo.cause;
    }
  };
  if (const auto tier = one_session(desk, *s, blocks)) {
    auto lo = run_builder(desk, tid, head + all, blocks, *tier, look, "", false, approve_now);
    desk.trail(tid, level_entry(0, "builder", {{"at", "root"}, {"model", *tier}, {"attempt", std::to_string(look)}, {"outcome", lo.status}}));
    add(lo, "builder");
    return out;
  }
  for (const auto& b : blocks) {
    if (base::cancel_requested()) {
      out.status = "cancelled";
      break;
    }
    auto lo = run_worker(desk, {.block = b, .ticket = tid, .task = head + of_block[b], .difficulty = "S", .approve_now = approve_now});
    add(lo, b);
    if (lo.status == "cancelled") break;
  }
  return out;
}

}  // namespace

DesignRounds design_rounds(Desk& desk, const std::string& tid, const std::string& request, const std::vector<std::string>& limit,
                           const std::function<std::string()>& check, const LeafToolHost::ApproveNow& approve_now) {
  DesignRounds r;
  auto note_line = [&](const std::string& text) { r.lines.push_back({"note", "designer: " + text, {}, 0}); };
  const std::string who = tid.empty() ? "implement" : tid;
  std::string history;
  for (int look = 1;; ++look) {
    if (base::cancel_requested()) {
      r.cancelled = true;
      return r;
    }
    desk.say(fmt::format("{}: the designer looks at the program{}", who, look > 1 ? " again" : ""));
    auto d = run_designer(desk, tid, request, look, history);
    r.tokens += d.tokens;
    r.cost += d.cost;
    if (d.status == "cancelled") {
      r.cancelled = true;
      return r;
    }
    if (d.status == "nothing") {
      note_line("nothing to look at: " + d.cause);
      return r;
    }
    desk.trail(tid, level_entry(0, "designer", {{"at", "root"}, {"model", d.tier}, {"attempt", std::to_string(look)}, {"outcome", d.status}}));
    const std::string shots = d.shots > 0 ? fmt::format(" ({} screenshot(s) in {})", d.shots, base::rel_str(desk.root, design_dir(desk, tid))) : "";
    if (d.status == "unseen") {
      note_line("the model did not see the screenshots: " + shorten(d.cause.empty() ? d.summary : d.cause, 300));
      return r;
    }
    if (d.status == "ok") {
      note_line(fmt::format("the picture is in order{}: {}{}", look > 1 ? fmt::format(" after {} fix(es)", look - 1) : "",
                            shorten(d.summary, 400), shots));
      return r;
    }
    if (d.status != "defects") {
      note_line("could not look: " + shorten(d.cause, 400));
      return r;
    }
    std::string list;
    for (const auto& x : d.defects) list += fmt::format("{}{}: {}", list.empty() ? "" : "; ", x.block, x.what);
    if (look > kDesignFixes) {
      note_line(fmt::format("left after {} fixes: {}{}", kDesignFixes, shorten(list, 1200), shots));
      return r;
    }
    desk.say(fmt::format("{}: the designer found {} defect(s), they go to the code", who, d.defects.size()));
    auto f = fix_design(desk, tid, d.defects, limit, look, approve_now);
    r.tokens += f.tokens;
    r.cost += f.cost;
    if (f.status == "cancelled") {
      r.cancelled = true;
      return r;
    }
    if (f.files.empty()) {
      note_line(fmt::format("found{}: {}; not fixed: {}", shots, shorten(list, 800), shorten(f.cause.empty() ? f.fix : f.cause, 300)));
      return r;
    }
    r.fixed = true;
    r.lines.push_back({"fix", fmt::format("design (look {}): {}", look, shorten(f.fix.empty() ? list : f.fix, 600)), {}, 0});
    r.lines.push_back({"files", "design: " + f.files, {}, 0});
    history += fmt::format("look {} found: {}\nthen changed: {} ({})\n", look, list, f.files, shorten(f.fix, 400));
    if (auto broken = check ? check() : std::string(); !broken.empty()) {
      note_line("after the fix of the picture the project is not whole: " + shorten(broken, 400));
      r.broken = std::move(broken);
      return r;
    }
  }
}

std::string design_after_implement(Desk& desk, const std::string& idea, const std::function<std::string()>& check, std::string* broken) {
  if (!desk.cfg.designer_on || base::cancel_requested()) return {};
  auto d = design_rounds(desk, "", "Write the program of the idea: " + idea, {}, check, {});
  std::string out;
  for (const auto& l : d.lines) out += (l.key == "note" ? std::string() : l.key + " ") + l.text + "\n";
  if (d.cost > 0) out += fmt::format("designer and its fixes: ${:.4f}\n", d.cost);
  if (broken != nullptr) *broken = d.broken;
  return out;
}

}  // namespace kk::agents
