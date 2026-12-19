#include "highlight.hpp"

#include "kk/analysis/snapshot.hpp"
#include "kk/gui/state.hpp"
#include "kk/project/tickets.hpp"

namespace kk::gui {

namespace {

// Everything inside the group `id`.
void add_inside(const Units& units, const std::string& id, std::set<std::string>& out) {
  for (const auto& u : units.all()) {
    if (u.starts_with(id + ".")) out.insert(u);
  }
}

}  // namespace

Highlight find_highlight(const State& s, const Model& m, Units& units, const std::string& hover_unit, const std::string& hover_frame) {
  Highlight h;
  for (const auto& p : s.lit.pinned) {
    if (units.contains(p)) h.focus.insert(p);
  }
  if (!hover_unit.empty() && units.contains(hover_unit)) h.focus.insert(hover_unit);
  if (const auto& t = units.of(s.lit.tree_hover); !t.empty()) h.focus.insert(t);
  if (!hover_frame.empty()) add_inside(units, hover_frame, h.focus);

  for (const auto& id : s.lit.picked) {  // on the unit that holds it, or on everything inside it when it is opened in place
    if (const auto& u = units.of(id); !u.empty()) {
      h.picked.insert(u);
    } else {
      add_inside(units, id, h.picked);
    }
  }
  h.lit = h.focus;
  h.lit.insert(h.picked.begin(), h.picked.end());
  h.dimming = !h.lit.empty();
  h.soft = h.focus.empty();
  if (!h.dimming) return h;

  const bool selection = !s.lit.picked.empty();
  for (const auto& l : m.snap->links) {
    if (!selection) break;
    if (l.kind == "use" && !s.req.show_use) continue;
    if (!project::in_scope(s.lit.picked, l.src_block) || !project::in_scope(s.lit.picked, l.dst_block)) continue;
    const auto& a = units.of(l.src_block);
    const auto& b = units.of(l.dst_block);
    if (!a.empty() && !b.empty() && a != b) h.picked_pairs.emplace(a, b);
  }
  for (const auto& l : m.snap->links) {
    if (l.kind == "use" && !s.req.show_use) continue;
    const auto& a = units.of(l.src_block);
    const auto& b = units.of(l.dst_block);
    if (a.empty() || b.empty() || a == b || !h.pair(a, b) || units.hidden(a, b)) continue;
    h.lit.insert(a);
    h.lit.insert(b);
  }
  return h;
}

}  // namespace kk::gui
