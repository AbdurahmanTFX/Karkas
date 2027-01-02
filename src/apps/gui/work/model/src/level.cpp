#include "level.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <set>
#include <string>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/gui/metrics.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

namespace {

// The level with what a change adds to it: a new block stands where it will stand when the change is approved.
analysis::Snapshot with_new(const analysis::Snapshot& snap, const ChangeGhost& change) {
  analysis::Snapshot out;
  out.blocks = snap.blocks;
  out.links = snap.links;
  out.top_level = snap.top_level;
  for (const auto& g : change.blocks) {
    analysis::BlockRow row;
    row.id = g.id;
    row.parent = project::parent_id(g.id);
    row.kind = g.kind;
    row.purpose = g.purpose;
    out.blocks.push_back(std::move(row));
  }
  std::ranges::sort(out.blocks, {}, &analysis::BlockRow::id);
  for (const auto& g : change.blocks) {
    const auto parent = project::parent_id(g.id);
    if (parent.empty()) out.top_level.push_back(g.id);
    const auto in = std::ranges::lower_bound(out.blocks, parent, {}, &analysis::BlockRow::id);
    if (in != out.blocks.end() && in->id == parent) in->children.push_back(g.id);
  }
  for (const auto& l : change.links) {
    if (!l.added) continue;
    analysis::LinkRow row;
    row.src_block = l.src_block;
    row.dst_block = l.dst_block;
    row.kind = l.kind;
    out.links.push_back(std::move(row));
  }
  return out;
}

}  // namespace

void lay_out(Model& m, const layout::LayoutStore& store, layout::ILayoutEngine& engine) {
  const auto& snap = *m.snap;
  const auto& req = m.req;
  // Default size of a block (scaled by the settings); the GUI computes the same base.
  const double scale = std::clamp(static_cast<double>(req.block_scale), static_cast<double>(kMinBlockScale), static_cast<double>(kMaxBlockScale));
  const bool over = req.over && !req.change.empty() && m.ghost.id == req.change;
  const auto added = [&](const std::string& id) {
    const auto it = over ? std::ranges::find(m.ghost.blocks, id, &GhostBlock::id) : m.ghost.blocks.end();
    return it == m.ghost.blocks.end() ? nullptr : &*it;
  };
  const layout::Measure measure = [&](const analysis::BlockRow& b) {
    if (const auto* g = added(b.id)) return ghost_size(g->ports.size());
    const auto [left, right] = pin_rows(snap, b);
    const auto [w, h] = base_block_size(b.id, b.kind, b.purpose, left, right, req.char_w, req.line_h);
    return std::make_pair(std::max(w * scale, static_cast<double>(kMinBlockW)), std::max(h * scale, static_cast<double>(kMinBlockH)));
  };
  m.graph = layout::level_graph(snap, req.scope, req.show_use, measure);
  const std::string view = req.scope.empty() ? "root" : req.scope;
  // Sizes set by hand on the picture win over the default ones.
  m.manual = store.manual(view);
  for (auto& n : m.graph.nodes) {
    const auto it = m.manual.find(n.id);
    if (it == m.manual.end() || it->second.w <= 0 || it->second.h <= 0) continue;
    n.w = std::clamp(it->second.w, static_cast<double>(kMinBlockW), static_cast<double>(kMaxBlockW));
    n.h = std::clamp(it->second.h, static_cast<double>(kMinBlockH), static_cast<double>(kMaxBlockH));
  }
  m.level = store.get(view, m.graph, engine);
  std::string shown = view;
  if (!req.expanded.empty() || req.all_levels) {
    // Groups opened in place (Shift+double-click): a nested layout of this level; the
    // visible blocks are its non-frame boxes. Not saved: a temporary view.
    const std::set<std::string> open(req.expanded.begin(), req.expanded.end());
    const auto all = over ? with_new(snap, m.ghost) : analysis::Snapshot();
    m.nested = layout::layout_nested(over ? all : snap, req.scope, [&](const std::string& id) { return req.all_levels || open.contains(id); }, req.show_use, measure, engine);
    std::string key;
    m.graph.nodes.clear();
    m.graph.edges.clear();
    m.level.pos.clear();
    for (const auto& b : m.nested) {
      if (added(b.id) != nullptr) key += fmt::format("|+{}:{:.0f}x{:.0f}", b.id, b.w, b.h);
      if (b.group || added(b.id) != nullptr) continue;
      m.graph.nodes.push_back({b.id, b.w, b.h});
      m.level.pos[b.id] = layout::Pos{b.x, b.y};
    }
    shown += key + (req.all_levels ? "|all" : "|open:" + base::join(req.expanded, ","));
  }
  m.layout_key = shown + "|" + layout::graph_hash(m.graph) + (req.show_use ? "|use" : "");
}

}  // namespace kk::gui
