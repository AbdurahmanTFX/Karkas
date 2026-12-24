#include "arrange.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"
#include "line_shapes.hpp"
#include "manual_layout.hpp"

namespace kk::gui {

namespace {

// The level as the layout sees it, with the sizes the blocks have now.
layout::Graph graph_of(const Frame& f) {
  const theme::SchemaText text;
  layout::Graph g = f.m.graph;
  const double title_line = kPadY + ImGui::GetTextLineHeight() * 0.5;  // block points sit on the title line
  for (auto& n : g.nodes) {
    if (auto it = f.places.find(n.id); it != f.places.end()) {
      n.w = it->second.b.x - it->second.a.x;
      n.h = it->second.b.y - it->second.a.y;
    }
    n.anchor = std::min(title_line, n.h / 2);
  }
  g.node_sep = std::max(g.node_sep, 40.0);
  g.rank_sep = std::max(g.rank_sep, 120.0);
  return g;
}

}  // namespace

void Arrange::buttons(const Model& m) {
  if (undo_ && undo_->view != view_name(m)) undo_.reset();  // another level: no way back
  const bool nested = !m.nested.empty() || !s_.req.expanded.empty() || s_.req.all_levels;
  ImGui::BeginDisabled(nested || m.graph.nodes.empty() || s_.settings.schema_locked);
  const std::string label = nested ? ui::tip(tr("Arrange"), tr("Works on one level: close the opened groups first")) : std::string(tr("Arrange"));
  if (ui::icon_button("tb_arrange", Icon::Arrange, label.c_str())) s_.ask.arrange = true;
  ImGui::EndDisabled();
  if (!undo_) return;
  ImGui::SameLine(0, 2);
  ImGui::BeginDisabled(s_.settings.schema_locked);
  if (ui::icon_button("tb_arrange_undo", Icon::Undo, tr("Back to how it was"))) undo(m);
  ImGui::EndDisabled();
}

void Arrange::undo(const Model& m) {
  const Undo before = *std::exchange(undo_, std::nullopt);
  for (const auto& [key, pts] : before.bends) {
    bends_.straighten(key);
    if (!pts.empty()) bends_.points[key] = pts;
    if (before.ortho.contains(key)) bends_.ortho.insert(key);
  }
  bends_.changed();
  bends_.save();
  layout_.replace(m, before.manual);
}

Arrange::Undo Arrange::remember(const Frame& f, const LinePlan& plan) const {
  Undo undo{view_name(f.m), f.m.manual, {}, {}};
  for (const auto& p : plan.lines()) {
    auto it = bends_.points.find(p.key);
    undo.bends[p.key] = it == bends_.points.end() ? std::vector<ImVec2>{} : it->second;
    if (bends_.ortho.contains(p.key)) undo.ortho.insert(p.key);
  }
  return undo;
}

void Arrange::run(const Frame& f, const LinePlan& plan) {
  if (f.nested || f.m.graph.nodes.empty()) return;
  const layout::Graph g = graph_of(f);
  auto arranged = layout::SugiyamaEngine().layout(g);
  if (!arranged) return;
  Undo before = remember(f, plan);
  std::map<std::string, layout::Pos> places;
  std::map<std::string, ImVec2> centers;
  for (const auto& n : g.nodes) {
    const auto spot = arranged->pos[n.id];
    layout::Pos p{spot.x, spot.y};
    if (auto manual = f.m.manual.find(n.id); manual != f.m.manual.end()) {
      p.w = manual->second.w;
      p.h = manual->second.h;
    }
    places[n.id] = p;
    centers[n.id] = ImVec2(static_cast<float>(spot.x + n.w / 2), static_cast<float>(spot.y + n.h / 2));
  }
  std::map<std::tuple<std::string, std::string, std::string>, const layout::Route*> routes;
  for (const auto& r : arranged->routes) routes[{r.from, r.to, r.kind}] = &r;
  for (const auto& p : plan.lines()) {
    if (p.ghost_link != nullptr) continue;
    auto it = routes.find({p.a, p.b, p.kind});
    if (it == routes.end() || it->second->points.empty() || !centers.contains(p.a) || !centers.contains(p.b)) {
      bends_.straighten(p.key);
      continue;
    }
    std::vector<ImVec2> rel;
    for (const auto& pt : it->second->points) rel.push_back(bend_rel(centers[p.a], centers[p.b], ImVec2(static_cast<float>(pt.x), static_cast<float>(pt.y))));
    bends_.points[p.key] = std::move(rel);
    bends_.ortho.insert(p.key);
  }
  bends_.changed();
  bends_.save();
  undo_ = std::move(before);
  layout_.replace(f.m, places);
  s_.ask.fit_frames = 4;
}

}  // namespace kk::gui
