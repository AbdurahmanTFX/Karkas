#include "level.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/gui/metrics.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

void lay_out(Model& m, const layout::LayoutStore& store, layout::ILayoutEngine& engine) {
  const auto& snap = *m.snap;
  const auto& req = m.req;
  // Default size of a block (scaled by the settings); the GUI computes the same base.
  const double scale = std::clamp(static_cast<double>(req.block_scale), static_cast<double>(kMinBlockScale), static_cast<double>(kMaxBlockScale));
  const layout::Measure measure = [&](const analysis::BlockRow& b) {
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
    m.nested = layout::layout_nested(snap, req.scope, [&](const std::string& id) { return req.all_levels || open.contains(id); }, req.show_use, measure, engine);
    m.graph.nodes.clear();
    m.graph.edges.clear();
    m.level.pos.clear();
    for (const auto& b : m.nested) {
      if (b.group) continue;
      m.graph.nodes.push_back({b.id, b.w, b.h});
      m.level.pos[b.id] = layout::Pos{b.x, b.y};
    }
    shown += req.all_levels ? "|all" : "|open:" + base::join(req.expanded, ",");
  }
  m.layout_key = shown + "|" + layout::graph_hash(m.graph) + (req.show_use ? "|use" : "");
}

}  // namespace kk::gui
