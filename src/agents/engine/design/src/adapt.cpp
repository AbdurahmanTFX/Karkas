#include "kk/agents/adapt.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "kk/agents/adapt_tools.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/edit.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

namespace {

bool placeholder_purpose(const std::string& p) { return p.empty() || p.starts_with("code of "); }

// The groups adapt visits under `scope` ("" = everything, the top level first), parents before children.
std::vector<std::string> adapt_groups(const project::Schema& s, const std::string& scope) {
  std::vector<std::string> out;
  if (scope.empty()) out.emplace_back();
  std::vector<const project::Block*> groups;
  for (const auto& b : s.blocks) {
    if (b.kind != project::BlockKind::Group) continue;
    if (!scope.empty() && b.id != scope && !project::Schema::is_under(scope, b.id)) continue;
    groups.push_back(&b);
  }
  std::stable_sort(groups.begin(), groups.end(), [](const project::Block* a, const project::Block* b) { return a->depth < b->depth; });
  for (const auto* g : groups) out.push_back(g->id);
  return out;
}

// What the architect sees of a group for adapt: its view and, per child, kind, purpose (placeholders marked),
// files and public names.
std::string adapt_context(analysis::Views views, const project::Schema& s, const std::string& group) {
  std::string out = "--- the group " + (group.empty() ? std::string("(top level)") : group) + "\n";
  if (group.empty()) {
    out += views.overview();
  } else if (auto v = views.view(group, 1)) {
    out += *v;
  }
  out += "--- its children\n";
  for (const auto* c : s.children(group)) {
    out += fmt::format("{} ({}) purpose: {}{}\n", c->id, c->kind_name(), c->purpose.value,
                       placeholder_purpose(c->purpose.value) ? "  [placeholder: write one]" : "");
    if (auto files = c->file_list(); !files.empty()) out += "  files: " + base::join(files, " ") + "\n";
    std::vector<std::string> fns;
    for (const auto& p : c->ports) {
      if (p.dir == project::PortDir::Fn) fns.push_back(p.name);
    }
    if (!fns.empty()) out += "  public: " + base::join(fns, ", ") + "\n";
    if (c->kind == project::BlockKind::Group) out += fmt::format("  children: {}\n", c->children.size());
  }
  return out;
}

}  // namespace

Result<std::string> adapt_estimate(Desk& desk, const std::string& scope_in, bool direct) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  const std::string scope = scope_in == "root" || scope_in == "all" ? std::string() : scope_in;
  if (!scope.empty() && (s->find(scope) == nullptr || s->find(scope)->kind != project::BlockKind::Group)) {
    return kk::fail("adapt", "not a group: " + scope);
  }
  std::string out;
  std::size_t total = 0;
  const auto system = desk.prompt("adapt", {{"target", "x"}});
  for (const auto& g : adapt_groups(*s, scope)) {
    std::lock_guard lk(desk.mu);
    auto tokens = base::estimate_tokens(system) + base::estimate_tokens(adapt_context(analysis::Views(*desk.idx), *s, g));
    total += tokens;
    out += fmt::format("  {:<32} ~{} tokens in\n", g.empty() ? std::string("(top level)") : g, tokens);
  }
  out = fmt::format("adapt {}: {} groups, ~{} input tokens for the first requests ({} mode; reading code in agent mode adds more)\n",
                    scope.empty() ? std::string("the project") : scope, adapt_groups(*s, scope).size(), total, direct ? "direct" : "agent") +
        out;
  return out;
}

Result<std::string> adapt(Desk& desk, const std::string& scope_in, bool direct, bool apply) {
  auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  const std::string scope = scope_in == "root" || scope_in == "all" ? std::string() : scope_in;
  if (!scope.empty() && (s->find(scope) == nullptr || s->find(scope)->kind != project::BlockKind::Group)) {
    return kk::fail("adapt", "not a group: " + scope);
  }
  std::string out;
  std::vector<std::string> queue = adapt_groups(*s, scope);
  const auto stamp = fmt::format("{}", base::unix_now());
  for (std::size_t qi = 0; qi < queue.size(); ++qi) {
    const std::string group = queue[qi];
    s = desk.schema();
    if (!s) return std::unexpected(s.error());
    if (!group.empty() && s->find(group) == nullptr) {
      out += fmt::format("group {}: gone (renamed or moved by an earlier edit), skipped\n", group);
      continue;
    }
    if (s->children(group).empty()) continue;
    const std::string label = group.empty() ? std::string("(top level)") : group;
    AgentSpec spec;
    spec.role = Role::Architect;
    spec.role_name = "adapt";
    spec.block = group.empty() ? "root" : group;
    spec.tier = desk.tier_for("adapt", "strong", group);
    spec.system_text = desk.prompt("adapt", {{"target", label}});
    {
      std::lock_guard lk(desk.mu);
      spec.context_text = adapt_context(analysis::Views(*desk.idx), *s, group);
    }
    spec.context_text += project::pinned_section(group, project::pins_for(*s, group));
    spec.task_text = direct ? "Adapt the children of " + label + " from what you see above, then call submit_adaptation once."
                            : "Adapt the children of " + label + ": read what you need (view, read_file), then call submit_adaptation once.";
    spec.max_steps = direct ? 2 : desk.cfg.max_steps_architect;
    spec.max_tokens = desk.cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);
    AdaptToolHost host(*desk.idx, *s, group, direct);
    auto res = desk.run(spec, host);
    if (res.outcome == "cancelled") return kk::fail("cancelled", "adapt stopped by the user");
    if (res.outcome == "error") return kk::fail("adapt", res.error);
    if (res.terminal_tool != "submit_adaptation") {
      out += fmt::format("group {}: no adaptation submitted ({})\n", label, res.outcome);
      continue;
    }
    // Keep only the edits of this group's children; the rest is dropped and named.
    auto inside = [&](const std::string& id) { return group.empty() ? !id.empty() && id != "root" : project::Schema::is_under(group, id) && id != group; };
    std::vector<std::string> kept, dropped;
    for (const auto& raw : base::split(host.script(), '\n')) {
      std::string line(base::trim(raw));
      if (line.empty() || line.starts_with('#')) continue;
      auto words = base::split(line, ' ');
      std::erase_if(words, [](const std::string& w) { return w.empty(); });
      bool ok = false;
      if (words.size() >= 3) {
        const auto& cmd = words[0];
        const auto& id = words[1];
        if (cmd == "purpose") ok = inside(id) || id == group;
        if (cmd == "rename" || cmd == "add-group") ok = inside(id);
        if (cmd == "move") ok = inside(id) && (words[2] == (group.empty() ? "root" : group) || inside(words[2]));
      }
      (ok ? kept : dropped).push_back(line);
    }
    // Guarantees of leaves and shared blocks inside the group: one proposed change for the human.
    std::map<std::string, std::vector<std::string>> invs;
    for (const auto& raw : base::split(host.guarantees(), '\n')) {
      std::string line(base::trim(raw));
      if (!line.starts_with("inv ")) continue;
      auto rest = std::string(base::trim(line.substr(4)));
      auto sp = rest.find(' ');
      if (sp == std::string::npos) continue;
      auto id = rest.substr(0, sp);
      const auto* b = s->find(id);
      if (b == nullptr || !inside(id) || !(b->kind == project::BlockKind::Leaf || b->kind == project::BlockKind::Shared)) {
        dropped.push_back(line);
        continue;
      }
      invs[id].push_back(std::string(base::trim(rest.substr(sp + 1))));
    }
    std::string change_note;
    if (!invs.empty()) {
      std::string diff;
      for (const auto& [id, list] : invs) {
        diff += "~ @block " + id + "\n";
        for (const auto& t : list) diff += "+ inv     " + t + "\n";
      }
      auto c = edit::propose_change(desk.root, "adapt", "guarantees proposed by karkas adapt for " + label, diff);
      change_note = c ? fmt::format(", guarantees proposed as {}", c->id) : ", guarantees not proposed: " + c.error().message;
    }
    std::string script = fmt::format("# karkas adapt {} — {}\n", label, base::trim(host.report()));
    for (const auto& k : kept) script += k + "\n";
    auto file = desk.root / ".karkas" / "adapt" / fmt::format("{}-{}.edit", stamp, group.empty() ? std::string("top") : group);
    if (!kept.empty()) (void)base::write_file(file, script);
    out += fmt::format("group {}: {} edits{}{}{}\n", label, kept.size(), dropped.empty() ? std::string() : fmt::format(" ({} dropped)", dropped.size()),
                       change_note, kept.empty() ? std::string() : " — " + base::rel_str(desk.root, file));
    for (const auto& d : dropped) out += "  dropped: " + d + "\n";
    if (apply && !kept.empty()) {
      auto r = edit::apply_edit_script(desk.root, script);
      desk.reindex();
      out += fmt::format("  applied {} edits{}\n", r.applied, r.error.empty() ? std::string() : "; stopped: " + r.error);
    }
  }
  if (!apply) out += "Review the scripts, then apply them in this order: karkas edit batch <file> (guarantees: karkas approve C-NNNN)\n";
  return out;
}

}  // namespace kk::agents
