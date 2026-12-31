#pragma once
// The lines of the level and where they attach: made again only when the model, a block's place or size, the ghost of a change
// or "use links" change — not every frame (ADR 0021).
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "bends.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/gui/worker.hpp"
#include "places.hpp"
#include "sockets.hpp"
#include "units.hpp"

namespace kk::gui {

// The names the ids of the points are made of: a port of a block, the block's own in/out point on one side.
std::string pin_key(const std::string& block, const std::string& port, std::string_view side);
std::string point_key(const std::string& unit, bool input, char side);

// A line to draw: data/event port to port, call/use/state between block points (bundled), "handed" from a block to the one of the library
// that works with it (takes= of its line origin, docs/adr/0123).
struct Planned {
  std::string kind, a, b;               // units (or "ghost:<id>")
  std::string src_port, dst_port;       // data/event: ports at the leaf ends
  bool port_a = false, port_b = false;  // the end is a port row (else the block point)
  char side_a = 'R', side_b = 'L';
  std::vector<const analysis::LinkRow*> rows;  // the links it shows (bundles: several)
  const GhostLink* ghost_link = nullptr;       // a link the change adds or removes
  // Pin ids of both ends, the id of the line, and its key across levels: kind, its two blocks (and ports) — for its bends.
  std::uintptr_t from_port = 0, from_block = 0, to_port = 0, to_fn = 0, to_block = 0;
  std::uintptr_t lid = 0;
  std::string key;
};

// A port row of a block, made once per plan.
struct PortLine {
  std::uintptr_t pid = 0;
  std::string label, dir;
  std::string name;  // "block:port:dir"
  SocketShape shape = SocketShape::Circle;
  bool used = false, added = false, removed = false;
};

// The change shown over the schema, as far as this level shows it.
struct GhostView {
  bool on = false;
  std::vector<const GhostBlock*> blocks;                         // those it adds here
  std::map<std::string, std::vector<const GhostPort*>> ports;  // block → ports it adds or removes
  [[nodiscard]] std::string unit(const std::string& id) const;  // "ghost:<id>" of a block it adds here, else ""
};

class LinePlan {
 public:
  using Sides = std::map<char, std::set<std::string>>;             // side → the kinds of lines there
  using Columns = std::pair<std::vector<PortLine>, std::vector<PortLine>>;  // left, right

  struct View {  // what the lines are planned for
    const Model& m;
    Units& units;
    const Places& places;
    const Bends& bends;
    const GhostView& ghost;
    bool show_use, direct_only, nested;
  };
  void refresh(const View& v);

  [[nodiscard]] const std::vector<Planned>& lines() const { return lines_; }
  [[nodiscard]] const Sides& in_points(const std::string& unit) const;
  [[nodiscard]] const Sides& out_points(const std::string& unit) const;
  [[nodiscard]] bool has_in(const std::string& unit) const { return in_points_.contains(unit); }
  [[nodiscard]] bool has_out(const std::string& unit) const { return out_points_.contains(unit); }
  [[nodiscard]] char port_side(const std::string& block, const std::string& port, const std::string& dir) const;
  // The port rows of a block, kept with the plan: empty until the card of the block has filled them.
  Columns& columns(const std::string& unit) { return columns_[unit]; }
  [[nodiscard]] bool event_port(const std::string& unit, const std::string& port) const { return event_ports_.contains(unit + ":" + port); }

 private:
  void add_links(const View& v);
  void add_handed(const View& v);
  void add_port_line(const View& v, const std::string& kind, const std::string& a, const std::string& b, const std::string& sp, const std::string& dp,
                     bool leaf_a, bool leaf_b, const analysis::LinkRow* row, const GhostLink* gl);
  void add_bundle(const View& v, const std::string& kind, const std::string& a, const std::string& b, const analysis::LinkRow* row);
  void name_points();  // the points each block needs; ids and keys of the lines

  std::size_t sig_ = 0;
  std::vector<Planned> lines_;
  std::vector<analysis::LinkRow> handed_;  // what the rows of the lines "handed" point to
  std::unordered_map<std::string, std::pair<int, int>> port_votes_;  // "block:port:dir" → (left, right)
  std::unordered_map<std::string, Sides> in_points_, out_points_;
  std::unordered_set<std::string> event_ports_;  // "block:port" with event lines (diamond sockets)
  std::unordered_map<std::string, Columns> columns_;
  std::map<std::string, std::size_t> bundle_at_;  // "a|b|kind" → its line
};

}  // namespace kk::gui
