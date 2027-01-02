#include "lines.hpp"

#include <fmt/format.h>
#include <imgui_internal.h>
#include <imgui_node_editor.h>

#include <algorithm>
#include <cmath>

#include "flow_arrows.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/project/schema.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

bool flows_from_a(const Planned& p) { return p.kind == "data" || p.kind == "event" || p.kind == "handed"; }

// The change removes one of the links the line shows.
bool removed(const ChangeGhost& change, const Planned& p) {
  return std::any_of(change.links.begin(), change.links.end(), [&](const GhostLink& g) {
    return !g.added && std::any_of(p.rows.begin(), p.rows.end(), [&](const analysis::LinkRow* l) {
      return l->kind == g.kind && l->src_block == g.src_block && l->dst_block == g.dst_block && (g.dst_port.empty() || l->dst_port == g.dst_port);
    });
  });
}

bool mouse_free(ImGuiMouseButton b) { return !ImGui::IsMouseDown(b) || ImGui::IsMouseClicked(b); }

}  // namespace

const Planned* Lines::find(std::uintptr_t lid) const {
  auto it = by_id_.find(lid);
  return it == by_id_.end() ? nullptr : it->second;
}

std::vector<LinkDesc> Lines::links_of(const Planned& p) {
  std::vector<LinkDesc> out;
  for (const auto* l : p.rows) out.push_back(LinkDesc{l->kind, l->src_block, l->src_port, l->dst_block, l->dst_port});
  return out;
}

std::string Lines::bundle_text(const Planned& p) {
  if (p.rows.size() < 2) return {};
  std::vector<std::string> names;
  for (const auto* l : p.rows) {
    if (names.size() == 12) {
      names.emplace_back("…");
      break;
    }
    names.push_back(l->dst_port.empty() ? l->dst_block : l->dst_port);
  }
  return fmt::format(fmt::runtime(tr("{} → {}: {} {} links")), project::last_segment(p.a), project::last_segment(p.b), p.rows.size(), p.kind) + "\n" +
         base::join(names, ", ");
}

bool Lines::any_bent() const {
  return std::any_of(drawn_.begin(), drawn_.end(), [](const Drawn& d) { return d.bent; });
}

void Lines::straighten_all() {
  for (const auto& d : drawn_) {
    if (d.bent) bends_.straighten(d.line->key);
  }
  bends_.changed();
  bends_.save();
}

std::pair<ImVec4, float> Lines::style(const Frame& f, const Planned& p) const {
  float thick = p.kind == "handed" ? 1.0f : 2.0f;
  if (!flows_from_a(p)) {
    const float base = p.kind == "use" ? 1.0f : p.kind == "state" ? 3.0f : 2.0f;
    thick = base + std::min(3.0f, std::log2(static_cast<float>(p.rows.size())));
  }
  const std::string& start = flows_from_a(p) ? p.a : p.b;
  ImVec4 c = s_.settings.links_by_block && !start.starts_with("ghost:") ? with_alpha(s_.color_of(f.m, start), p.kind == "use" || p.kind == "handed" ? 0.6f : 0.9f)
                                                                        : link_color(p.kind);
  if (f.lit.dimming) {
    if (f.lit.pair(p.a, p.b)) {
      c.w = 1.0f;
      thick += 1.0f;
    } else {
      c.w = f.lit.soft ? 0.2f : 0.07f;
    }
  }
  if (f.ghost.on && removed(f.m.ghost, p)) c = theme::col(theme::kRed, 0.95f);
  return {c, thick};
}

void Lines::collect(Frame& f, const LinePlan& plan) {
  drawn_.clear();
  ghosts_.clear();
  by_id_.clear();
  drawn_.reserve(plan.lines().size());
  for (const auto& p : plan.lines()) {
    auto from = f.pins.resolve(p.from_port);
    if (from == 0) from = f.pins.resolve(p.from_block);
    auto to = f.pins.resolve(p.to_port);
    if (to == 0) to = f.pins.resolve(p.to_fn);
    if (to == 0) to = f.pins.resolve(p.to_block);
    const Socket* a = f.pins.socket(from);
    const Socket* b = f.pins.socket(to);
    if (a == nullptr || b == nullptr) continue;
    if (p.ghost_link != nullptr) {  // added (green) or removed (red): drawn over the others, not selectable
      ghosts_.push_back({*a, *b, theme::col(p.ghost_link->added ? theme::kGreen : theme::kRed, 0.95f)});
      continue;
    }
    by_id_[p.lid] = &p;
    const auto [color, thick] = style(f, p);
    const bool bent = !f.nested && bends_.points.contains(p.key);
    const bool own = bent || s_.settings.square_lines || f.nested;  // nested: routed around the blocks (ADR 0044)
    if (!own) ed::Link(p.lid, from, to, color, thick);
    drawn_.push_back({&p, *a, *b, color, thick, f.lit.dimming && f.lit.pair(p.a, p.b), bent, own});
  }
}

void Lines::draw(Frame& f) {
  strength_ = ed::GetStyle().LinkStrength;
  zoom_ = std::max(ed::GetCurrentZoom(), 0.05f);
  shape(f);
  find_hovered(f);
  draw_own(f);
  draw_handles(f);
  draw_arrows(f);
}

std::vector<ImVec2> Lines::points(const Frame& f, const Drawn& d) const {
  std::vector<ImVec2> q{d.from.c};
  ImVec2 a;
  ImVec2 b;
  if (d.bent && f.places.centers(d.line->a, d.line->b, &a, &b)) {
    if (auto it = bends_.points.find(d.line->key); it != bends_.points.end()) {
      for (const auto& r : it->second) q.push_back(bend_point(a, b, r));
    }
  }
  q.push_back(d.to.c);
  return q;
}

void Lines::shape(const Frame& f) {
  if (f.nested) {
    std::vector<NestedRoutes::Ends> ends;
    for (const auto& d : drawn_) ends.push_back({d.line->key, d.from, d.to});
    routes_.refresh(f.m, f.places, ends);
  }
  shapes_.assign(drawn_.size(), {});
  mids_.assign(drawn_.size(), {});
  for (std::size_t i = 0; i < drawn_.size(); ++i) shape(f, drawn_[i], shapes_[i], mids_[i]);
}

// A line the editor draws gets the same curve as the editor's; a bent one a smooth curve through the user's points (ADR 0022).
void Lines::shape(const Frame& f, const Drawn& d, std::vector<Seg>& out, Mids& mids) const {
  const auto q = points(f, d);
  if (f.nested) {
    if (const auto* way = routes_.find(d.line->key, d.from.c, d.to.c)) {
      rounded(*way, out);
      if (!out.empty()) return;
    }
    Mids none;  // no way around found (yet): right angles all the same
    if (square_path(q, d.from.dir, d.to.dir, out, none)) return;
  }
  if (d.bent && bends_.ortho.contains(d.line->key) && ortho_path(q, out)) return;  // its corners are its handles
  if (s_.settings.square_lines && square_path(q, d.from.dir, d.to.dir, out, mids)) return;
  spline(q, d.from.dir, d.to.dir, strength_, out);
  for (std::size_t j = 0; j < out.size(); ++j) mids.emplace_back(point_at(out[j], 0.5f), j);
}

void Lines::find_hovered(const Frame& f) {
  hover_ = -1;
  if (!handles_.dragged().empty()) {
    for (std::size_t i = 0; i < drawn_.size(); ++i) {
      if (drawn_[i].line->key == handles_.dragged()) hover_ = static_cast<int>(i);
    }
    if (hover_ < 0) handles_.drop();  // the line is gone (another model)
    return;
  }
  // Also in the frame of a press: the handle under it must exist to take it. Not while a block is dragged or the view panned.
  if (!f.hovered || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || !mouse_free(ImGuiMouseButton_Left) || !mouse_free(ImGuiMouseButton_Right)) return;
  // A block covers the lines under it: over a block the block keeps the hover (its links light up), and a line is taken only
  // at one of its bends, so a bend left over a block can still be moved. (Zoomed out, the lines near a small block would
  // otherwise cover most of it.)
  const ImVec2 mouse = ImGui::GetMousePos();  // canvas units inside the editor
  const bool over_block = std::any_of(f.places.begin(), f.places.end(), [&](const auto& b) { return b.second.holds(mouse); });
  hover_ = over_block ? bend_near(f, mouse, BendHandles::radius(zoom_) * 1.6f) : line_near(mouse, 7.0f / zoom_);
}

int Lines::bend_near(const Frame& f, ImVec2 mouse, float reach) const {
  int found = -1;
  for (std::size_t i = 0; i < drawn_.size(); ++i) {
    ImVec2 a;
    ImVec2 b;
    auto it = bends_.points.find(drawn_[i].line->key);
    if (!drawn_[i].bent || it == bends_.points.end() || !f.places.centers(drawn_[i].line->a, drawn_[i].line->b, &a, &b)) continue;
    for (const auto& r : it->second) {
      const ImVec2 c = bend_point(a, b, r);
      const float away = std::hypot(mouse.x - c.x, mouse.y - c.y);
      if (away < reach) {
        reach = away;
        found = static_cast<int>(i);
      }
    }
  }
  return found;
}

int Lines::line_near(ImVec2 mouse, float reach) const {
  int found = -1;
  for (std::size_t i = 0; i < drawn_.size(); ++i) {
    for (const auto& s : shapes_[i]) {
      const auto [x0, x1] = std::minmax({s[0].x, s[1].x, s[2].x, s[3].x});
      const auto [y0, y1] = std::minmax({s[0].y, s[1].y, s[2].y, s[3].y});
      if (mouse.x < x0 - reach || mouse.x > x1 + reach || mouse.y < y0 - reach || mouse.y > y1 + reach) continue;
      ImVec2 prev = s[0];
      for (int k = 1; k <= 24; ++k) {
        const ImVec2 cur = point_at(s, static_cast<float>(k) / 24.0f);
        const float away = segment_distance(mouse, prev, cur);
        if (away < reach) {
          reach = away;
          found = static_cast<int>(i);
        }
        prev = cur;
      }
    }
  }
  return found;
}

// They lie like the editor's own: on the underlay, under the blocks.
void Lines::draw_own(const Frame& f) const {
  auto* dl = ImGui::GetWindowDrawList();
  const int channel = dl->_Splitter._Current;
  dl->ChannelsSetCurrent(f.underlay);
  for (std::size_t i = 0; i < drawn_.size(); ++i) {
    const auto& d = drawn_[i];
    if (!d.own) continue;
    const bool hot = static_cast<int>(i) == hover_;
    auto stroke = [&](ImVec4 color, float thick) {
      for (const auto& s : shapes_[i]) dl->AddBezierCubic(s[0], s[1], s[2], s[3], ImGui::GetColorU32(color), thick);
    };
    if (hot) {
      stroke(with_alpha(d.color, 0.25f), d.thick + 6.0f);
      stroke(with_alpha(d.color, std::max(d.color.w, 0.9f)), d.thick + 1.0f);
    } else {
      stroke(d.color, d.thick);
    }
  }
  dl->ChannelsSetCurrent(channel);
}

void Lines::draw_handles(const Frame& f) {
  handles_.begin_frame();
  if (hover_ < 0 || f.nested || f.locked) return;  // the nested view is temporary: its lines are not bent by hand
  const auto i = static_cast<std::size_t>(hover_);
  const auto& d = drawn_[i];
  ImVec2 a;
  ImVec2 b;
  if (f.places.centers(d.line->a, d.line->b, &a, &b)) handles_.draw(d.line->key, a, b, mids_[i], d.color, zoom_);
}

// Where each line flows, running along the lines in focus; the links of the selected change as dashes.
void Lines::draw_arrows(const Frame& f) const {
  auto* dl = ImGui::GetWindowDrawList();
  const FlowArrows arrows(f.places);
  const float size = std::clamp(4.5f / zoom_, 3.0f, 14.0f);
  const float phase = static_cast<float>(std::fmod(s_.pulse * 0.35, 1.0));
  for (std::size_t i = 0; i < drawn_.size(); ++i) {
    ImVec4 c = drawn_[i].color;
    if (c.w < 0.2f) continue;
    c.w = std::min(1.0f, c.w + 0.05f);
    const ImU32 col = ImGui::GetColorU32(c);
    if (!drawn_[i].lit) {
      arrows.draw(dl, shapes_[i], 0.5f, col, size);
      continue;
    }
    for (int k = 0; k < 3; ++k) {
      arrows.draw(dl, shapes_[i], std::fmod(phase + static_cast<float>(k) / 3.0f, 1.0f) * 0.9f + 0.05f, col, size * 1.2f);
    }
  }
  std::vector<Seg> curve;
  for (const auto& g : ghosts_) {
    spline({g.from.c, g.to.c}, g.from.dir, g.to.dir, strength_, curve);
    const ImU32 col = ImGui::GetColorU32(g.color);
    ImVec2 prev = curve[0][0];
    for (int k = 1; k <= 40; ++k) {
      const ImVec2 cur = point_at(curve[0], static_cast<float>(k) / 40.0f);
      if (k % 2 == 1) dl->AddLine(prev, cur, col, 2.5f);
      prev = cur;
    }
    FlowArrows::draw(dl, curve[0], 0.5f, col, size * 1.3f);
  }
}

}  // namespace kk::gui
