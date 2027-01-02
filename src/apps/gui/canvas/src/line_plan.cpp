#include "line_plan.hpp"

#include <fmt/format.h>

#include <functional>

#include "kk/project/schema.hpp"
#include "line_shapes.hpp"
#include "node_text.hpp"

namespace kk::gui {

std::string pin_key(const std::string& block, const std::string& port, std::string_view side) {
  return fmt::format("pin:{}:{}:{}", block, port, side);
}

std::string point_key(const std::string& unit, bool input, char side) { return pin_key(unit, "", input ? "in" : "out") + "@" + std::string(1, side); }

std::string GhostView::unit(const std::string& id) const {
  for (const auto* g : blocks) {
    if (g->id == id) return "ghost:" + id;
  }
  return {};
}

namespace {

// A line shown as one per kind between two blocks; data and events go from port to port.
bool from_ports(const std::string& kind) { return kind == "data" || kind == "event"; }

std::size_t signature(const LinePlan::View& v) {
  std::size_t sig = std::hash<std::uint64_t>{}(v.m.serial) ^ std::hash<const void*>{}(v.m.snap.get());
  auto mix = [&](std::size_t x) { sig ^= x + 0x9e3779b97f4a7c15ULL + (sig << 6) + (sig >> 2); };
  mix(v.show_use ? 1 : 2);
  mix(v.direct_only ? 5 : 6);
  mix(v.ghost.on ? 3 : 4);
  mix(std::hash<std::string>{}(v.m.ghost.id));
  mix(static_cast<std::size_t>(v.bends.version()));
  for (const auto& n : v.m.graph.nodes) {
    const Box& bx = v.places.at(n.id);
    for (float x : {bx.a.x, bx.a.y, bx.b.x, bx.b.y}) mix(static_cast<std::size_t>(static_cast<long long>(x)));
  }
  return sig;
}

// The first and last bend of a line, placed between the centers of its two blocks; none in the nested view, which is a
// picture of its own.
bool bend_ends(const LinePlan::View& v, const std::string& key, const std::string& a, const std::string& b, ImVec2* first, ImVec2* last) {
  if (v.nested) return false;
  auto it = v.bends.points.find(key);
  ImVec2 ca;
  ImVec2 cb;
  if (it == v.bends.points.end() || it->second.empty() || !v.places.centers(a, b, &ca, &cb)) return false;
  *first = bend_point(ca, cb, it->second.front());
  *last = bend_point(ca, cb, it->second.back());
  return true;
}

std::string port_line_key(const Planned& p, const analysis::LinkRow& l) {
  return p.kind + "|" + p.a + "|" + p.b + "|" + l.src_block + ":" + l.src_port + ">" + l.dst_block + ":" + l.dst_port;
}

const LinePlan::Sides kNoSides;

}  // namespace

void LinePlan::refresh(const View& v) {
  const std::size_t sig = signature(v);
  if (sig == sig_) return;
  sig_ = sig;
  lines_.clear();
  port_votes_.clear();
  in_points_.clear();
  out_points_.clear();
  event_ports_.clear();
  columns_.clear();
  bundle_at_.clear();
  add_links(v);
  add_handed(v);
  name_points();
}

const LinePlan::Sides& LinePlan::in_points(const std::string& unit) const {
  auto it = in_points_.find(unit);
  return it == in_points_.end() ? kNoSides : it->second;
}

const LinePlan::Sides& LinePlan::out_points(const std::string& unit) const {
  auto it = out_points_.find(unit);
  return it == out_points_.end() ? kNoSides : it->second;
}

char LinePlan::port_side(const std::string& block, const std::string& port, const std::string& dir) const {
  const char usual = dir == "out" ? 'R' : 'L';
  auto it = port_votes_.find(block + ":" + port + ":" + (dir == "fn" ? "in" : dir));
  if (it == port_votes_.end()) return usual;
  const auto [left, right] = it->second;
  return left > right ? 'L' : right > left ? 'R' : usual;
}

void LinePlan::add_links(const View& v) {
  const auto& snap = *v.m.snap;
  for (const auto& l : snap.links) {
    if (l.kind == "use" && !v.show_use) continue;
    const auto& a = v.units.of(l.src_block);
    const auto& b = v.units.of(l.dst_block);
    if (a.empty() || b.empty() || a == b || v.units.hidden(a, b)) continue;
    const auto* ba = snap.block(a);
    const auto* bb = snap.block(b);
    if (ba == nullptr || bb == nullptr) continue;
    if (from_ports(l.kind)) {
      add_port_line(v, l.kind, a, b, l.src_port, l.dst_port, ba->kind != "group" && a == l.src_block, bb->kind != "group" && b == l.dst_block, &l, nullptr);
    } else {
      add_bundle(v, l.kind, a, b, &l);
    }
  }
  if (!v.ghost.on) return;
  for (const auto& gl : v.m.ghost.links) {
    if (gl.kind == "use" && !v.show_use) continue;
    std::string a = v.ghost.unit(gl.src_block);
    if (a.empty()) a = v.units.of(gl.src_block);
    std::string b = v.ghost.unit(gl.dst_block);
    if (b.empty()) b = v.units.of(gl.dst_block);
    if (a.empty() || b.empty() || a == b) continue;
    if (from_ports(gl.kind)) {
      const bool leaf_a = (a == gl.src_block || a == "ghost:" + gl.src_block) && !gl.src_port.empty();
      const bool leaf_b = (b == gl.dst_block || b == "ghost:" + gl.dst_block) && !gl.dst_port.empty();
      add_port_line(v, gl.kind, a, b, gl.src_port, gl.dst_port, leaf_a, leaf_b, nullptr, &gl);
    } else {
      auto [sa, sb] = v.places.sides(a, b, v.nested);
      Planned p{.kind = gl.kind, .a = a, .b = b, .side_a = sa, .side_b = sb, .ghost_link = &gl};
      lines_.push_back(std::move(p));
    }
  }
}

void LinePlan::add_handed(const View& v) {
  handed_.clear();
  if (v.m.schema == nullptr) return;
  for (const auto& b : v.m.schema->blocks) {
    const auto from = b.from_shop();
    if (!from) continue;
    for (const auto& id : from->takes) {
      if (v.m.snap->block(id) == nullptr) continue;
      analysis::LinkRow row;
      row.id = -1 - static_cast<std::int64_t>(handed_.size());  // no link of the index
      row.kind = "handed";
      row.src_block = id;
      row.dst_block = b.id;
      handed_.push_back(std::move(row));
    }
  }
  for (const auto& row : handed_) {
    const auto& a = v.units.of(row.src_block);
    const auto& b = v.units.of(row.dst_block);
    if (!a.empty() && !b.empty() && a != b) add_bundle(v, row.kind, a, b, &row);
  }
}

void LinePlan::add_port_line(const View& v, const std::string& kind, const std::string& a, const std::string& b, const std::string& sp, const std::string& dp,
                             bool leaf_a, bool leaf_b, const analysis::LinkRow* row, const GhostLink* gl) {
  Planned p{.kind = kind, .a = a, .b = b, .src_port = sp, .dst_port = dp, .port_a = leaf_a, .port_b = leaf_b, .ghost_link = gl};
  if (row != nullptr) p.rows.push_back(row);
  auto [sa, sb] = v.places.sides(a, b, v.nested);  // nested: sockets on the sides, where the gaps between ranks are
  ImVec2 first;
  ImVec2 last;
  const bool bent = row != nullptr && bend_ends(v, port_line_key(p, *row), a, b, &first, &last);
  if (bent) {
    sa = v.places.side_toward(a, first, false);
    sb = v.places.side_toward(b, last, false);
  }
  if (leaf_a) {
    sa = bent ? v.places.side_toward(a, first, true) : v.places.sides(a, b, true).first;
    auto& votes = port_votes_[a + ":" + sp + ":out"];
    (sa == 'L' ? votes.first : votes.second)++;
  }
  if (leaf_b) {
    sb = bent ? v.places.side_toward(b, last, true) : v.places.sides(a, b, true).second;
    auto& votes = port_votes_[b + ":" + dp + ":in"];
    (sb == 'L' ? votes.first : votes.second)++;
  }
  p.side_a = sa;
  p.side_b = sb;
  lines_.push_back(std::move(p));
}

void LinePlan::add_bundle(const View& v, const std::string& kind, const std::string& a, const std::string& b, const analysis::LinkRow* row) {
  auto [it, fresh] = bundle_at_.try_emplace(a + "|" + b + "|" + kind, lines_.size());
  if (!fresh) {
    lines_[it->second].rows.push_back(row);
    return;
  }
  auto [sa, sb] = v.places.sides(a, b, v.nested);
  ImVec2 first;
  ImVec2 last;
  if (bend_ends(v, kind + "|" + a + "|" + b, a, b, &first, &last)) {
    sa = v.places.side_toward(a, first, false);
    sb = v.places.side_toward(b, last, false);
  }
  lines_.push_back(Planned{.kind = kind, .a = a, .b = b, .side_a = sa, .side_b = sb, .rows = {row}});
}

void LinePlan::name_points() {
  for (auto& p : lines_) {
    if (!p.port_a) out_points_[p.a][p.side_a].insert(p.kind);
    if (!p.port_b) in_points_[p.b][p.side_b].insert(p.kind);
    if (p.kind == "event") {
      if (p.port_a) event_ports_.insert(p.a + ":" + p.src_port);
      if (p.port_b) event_ports_.insert(p.b + ":" + p.dst_port);
    }
    if (p.port_a) p.from_port = hid(pin_key(p.a, p.src_port, "out"));
    p.from_block = hid(point_key(p.a, false, p.side_a));
    if (p.port_b) {
      p.to_port = hid(pin_key(p.b, p.dst_port, "in"));
      p.to_fn = hid(pin_key(p.b, p.dst_port, "fn"));
    }
    p.to_block = hid(point_key(p.b, true, p.side_b));
    p.key = from_ports(p.kind) && !p.rows.empty() ? port_line_key(p, *p.rows.front()) : p.kind + "|" + p.a + "|" + p.b;
    if (p.ghost_link != nullptr) {
      p.lid = 1;  // not drawn by the editor
    } else if (from_ports(p.kind) || p.rows.size() == 1) {
      p.lid = hid(fmt::format("link:{}", p.rows.front()->id));
    } else {
      p.lid = hid(fmt::format("bundle:{}>{}:{}", p.a, p.b, p.kind));
    }
  }
}

}  // namespace kk::gui
