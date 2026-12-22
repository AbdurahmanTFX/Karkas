// Orthogonal lines around blocks in a fixed picture (docs/adr/0044): the "all levels" view, where blocks sit
// inside the frames of their groups and no layered route exists. A Hanan grid of the blocks' edges (kept a
// margin away) and the middles of the gaps between them; a shortest path per line that pays for its
// length, its turns, the frames it crosses and the pieces other lines took already; then pieces that lie on
// one line are spread apart.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>
#include <tuple>

#include "kk/layout/layout.hpp"

namespace kk::layout {

namespace {

constexpr double kEps = 0.01;

Point dir_of(char side) {
  switch (side) {
    case 'L': return {-1, 0};
    case 'T': return {0, -1};
    case 'B': return {0, 1};
    default: return {1, 0};
  }
}

bool horizontal(char side) { return side == 'L' || side == 'R'; }

// Sorted coordinates without near repeats.
std::vector<double> uniq(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  std::vector<double> out;
  for (double x : v) {
    if (out.empty() || x - out.back() > 0.5) out.push_back(x);
  }
  return out;
}

std::size_t index_of(const std::vector<double>& v, double x) {
  auto it = std::lower_bound(v.begin(), v.end(), x - 0.5);
  return static_cast<std::size_t>(it - v.begin());
}

// Points next to each other that lie on one line become one piece; repeated points go.
std::vector<Point> simplify(const std::vector<Point>& pts) {
  std::vector<Point> clean;
  for (const auto& p : pts) {
    if (!clean.empty() && std::fabs(clean.back().x - p.x) < kEps && std::fabs(clean.back().y - p.y) < kEps) continue;
    if (clean.size() >= 2) {
      const auto& u = clean[clean.size() - 2];
      const auto& v = clean.back();
      if ((std::fabs(u.x - v.x) < kEps && std::fabs(v.x - p.x) < kEps) || (std::fabs(u.y - v.y) < kEps && std::fabs(v.y - p.y) < kEps)) {
        clean.back() = p;
        continue;
      }
    }
    clean.push_back(p);
  }
  return clean;
}

// The Hanan grid of one picture and the lines routed on it one after another: a piece a line took costs the next ones more.
class Grid {
 public:
  Grid(const std::vector<Rect>& blocks, const std::vector<Rect>& frames, const std::vector<Wire>& wires, const RouteOptions& opt)
      : frames_(frames), opt_(opt), m_(opt.margin) {
    for (const auto& b : blocks) hard_.push_back({b.x0 - m_, b.y0 - m_, b.x1 + m_, b.y1 + m_});
    lanes(wires);
    pieces();
  }

  // A shortest path per line: states are (node, axis); turning costs `bend`. Empty when no way was found.
  std::vector<Point> route(const Wire& w) {
    const double inf = std::numeric_limits<double>::infinity();
    Point s = stub(w.from);
    Point t = stub(w.to);
    std::size_t si = index_of(xs_, s.x), sj = index_of(ys_, s.y), ti = index_of(xs_, t.x), tj = index_of(ys_, t.y);
    if (si >= nx_ || sj >= ny_ || ti >= nx_ || tj >= ny_ || !free_node_[id(si, sj)] || !free_node_[id(ti, tj)]) return {};
    std::fill(dist_.begin(), dist_.end(), inf);
    std::fill(prev_.begin(), prev_.end(), -1);
    using Item = std::pair<double, std::size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> heap;
    const std::size_t start_axis = horizontal(w.from.side) ? 0 : 1;
    const std::size_t end_axis = horizontal(w.to.side) ? 0 : 1;
    dist_[id(si, sj) * 2 + start_axis] = 0;
    heap.emplace(0.0, id(si, sj) * 2 + start_axis);
    std::size_t goal = id(ti, tj) * 2 + end_axis;
    while (!heap.empty()) {
      auto [d, st] = heap.top();
      heap.pop();
      if (d > dist_[st]) continue;
      if (st == goal) break;
      std::size_t node = st / 2;
      std::size_t axis = st % 2;
      std::size_t i = node / ny_;
      std::size_t j = node % ny_;
      auto relax = [&](std::size_t ni, std::size_t nj, std::size_t nax, double len, int frames_crossed, int used) {
        double c = d + len * (1.0 + opt_.shared * used) + (nax != axis ? opt_.bend : 0.0) + opt_.frame * frames_crossed;
        std::size_t ns = id(ni, nj) * 2 + nax;
        if (c < dist_[ns]) {
          dist_[ns] = c;
          prev_[ns] = static_cast<std::int64_t>(st);
          heap.emplace(c, ns);
        }
      };
      if (i + 1 < nx_ && h_ok_[id(i, j)]) relax(i + 1, j, 0, xs_[i + 1] - xs_[i], h_frames_[id(i, j)], h_used_[id(i, j)]);
      if (i > 0 && h_ok_[id(i - 1, j)]) relax(i - 1, j, 0, xs_[i] - xs_[i - 1], h_frames_[id(i - 1, j)], h_used_[id(i - 1, j)]);
      if (j + 1 < ny_ && v_ok_[id(i, j)]) relax(i, j + 1, 1, ys_[j + 1] - ys_[j], v_frames_[id(i, j)], v_used_[id(i, j)]);
      if (j > 0 && v_ok_[id(i, j - 1)]) relax(i, j - 1, 1, ys_[j] - ys_[j - 1], v_frames_[id(i, j - 1)], v_used_[id(i, j - 1)]);
      // Arriving along the wrong axis: a turn on the spot, so the end can still enter its socket straight.
      if (node == id(ti, tj) && axis != end_axis && d + opt_.bend < dist_[goal]) {
        dist_[goal] = d + opt_.bend;
        prev_[goal] = static_cast<std::int64_t>(st);
        heap.emplace(dist_[goal], goal);
      }
    }
    if (dist_[goal] == inf) return {};
    std::vector<std::size_t> nodes;
    for (std::int64_t st = static_cast<std::int64_t>(goal); st >= 0; st = prev_[static_cast<std::size_t>(st)]) {
      std::size_t node = static_cast<std::size_t>(st) / 2;
      if (nodes.empty() || nodes.back() != node) nodes.push_back(node);
    }
    std::reverse(nodes.begin(), nodes.end());
    for (std::size_t k = 0; k + 1 < nodes.size(); ++k) {  // the next lines pay for these pieces
      std::size_t a = std::min(nodes[k], nodes[k + 1]);
      std::size_t b = std::max(nodes[k], nodes[k + 1]);
      if (b - a == ny_) {
        ++h_used_[a];
      } else {
        ++v_used_[a];
      }
    }
    std::vector<Point> pts{w.from.at};
    for (auto node : nodes) pts.push_back({xs_[node / ny_], ys_[node % ny_]});
    pts.push_back(w.to.at);
    return simplify(pts);
  }

 private:
  // Where a line starts and ends: just outside its block, off its socket.
  Point stub(const Port& p) const {
    Point d = dir_of(p.side);
    return Point{p.at.x + d.x * (m_ + 0.5), p.at.y + d.y * (m_ + 0.5)};
  }

  std::size_t id(std::size_t i, std::size_t j) const { return i * ny_ + j; }

  bool inside(double x, double y) const {
    for (const auto& h : hard_) {
      if (x > h.x0 + kEps && x < h.x1 - kEps && y > h.y0 + kEps && y < h.y1 - kEps) return true;
    }
    return false;
  }

  // The lines of the grid: the edges of the blocks kept a margin away, lanes along the frames, the ends of the wires, and
  // the middles of wide gaps.
  void lanes(const std::vector<Wire>& wires) {
    for (const auto& h : hard_) {
      xs_.insert(xs_.end(), {h.x0, h.x1});
      ys_.insert(ys_.end(), {h.y0, h.y1});
    }
    for (const auto& f : frames_) {  // lanes outside and inside a frame's border
      xs_.insert(xs_.end(), {f.x0 - m_, f.x1 + m_, f.x0 + m_, f.x1 - m_});
      ys_.insert(ys_.end(), {f.y0 - m_, f.y1 + m_, f.y0 + m_, f.y1 - m_});
    }
    for (const auto& w : wires) {
      for (const auto& p : {stub(w.from), stub(w.to)}) {
        xs_.push_back(p.x);
        ys_.push_back(p.y);
      }
    }
    auto with_middles = [&](std::vector<double> v) {  // lines run down the middle of a wide gap
      v = uniq(std::move(v));
      std::vector<double> mid;
      for (std::size_t i = 0; i + 1 < v.size(); ++i) {
        if (v[i + 1] - v[i] > 3 * m_) mid.push_back((v[i] + v[i + 1]) / 2);
      }
      v.insert(v.end(), mid.begin(), mid.end());
      return uniq(std::move(v));
    };
    xs_ = with_middles(std::move(xs_));
    ys_ = with_middles(std::move(ys_));
    nx_ = xs_.size();
    ny_ = ys_.size();
  }

  // Pieces of the grid: to the right of (i, j) and below it, whether a block is in their way and how many frames they cross.
  void pieces() {
    free_node_.assign(nx_ * ny_, 0);
    for (std::size_t i = 0; i < nx_; ++i) {
      for (std::size_t j = 0; j < ny_; ++j) free_node_[id(i, j)] = inside(xs_[i], ys_[j]) ? 0 : 1;
    }
    h_ok_.assign(nx_ * ny_, 0);
    v_ok_.assign(nx_ * ny_, 0);
    h_frames_.assign(nx_ * ny_, 0);
    v_frames_.assign(nx_ * ny_, 0);
    for (std::size_t i = 0; i < nx_; ++i) {
      for (std::size_t j = 0; j < ny_; ++j) {
        if (!free_node_[id(i, j)]) continue;
        if (i + 1 < nx_ && free_node_[id(i + 1, j)]) {
          bool ok = true;
          double y = ys_[j];
          for (const auto& h : hard_) {
            if (y > h.y0 + kEps && y < h.y1 - kEps && xs_[i] < h.x1 - kEps && xs_[i + 1] > h.x0 + kEps) ok = false;
          }
          h_ok_[id(i, j)] = ok ? 1 : 0;
          for (const auto& f : frames_) {
            if (y <= f.y0 || y >= f.y1) continue;
            for (double bx : {f.x0, f.x1}) h_frames_[id(i, j)] += bx > xs_[i] && bx < xs_[i + 1] ? 1 : 0;
          }
        }
        if (j + 1 < ny_ && free_node_[id(i, j + 1)]) {
          bool ok = true;
          double x = xs_[i];
          for (const auto& h : hard_) {
            if (x > h.x0 + kEps && x < h.x1 - kEps && ys_[j] < h.y1 - kEps && ys_[j + 1] > h.y0 + kEps) ok = false;
          }
          v_ok_[id(i, j)] = ok ? 1 : 0;
          for (const auto& f : frames_) {
            if (x <= f.x0 || x >= f.x1) continue;
            for (double by : {f.y0, f.y1}) v_frames_[id(i, j)] += by > ys_[j] && by < ys_[j + 1] ? 1 : 0;
          }
        }
      }
    }
    h_used_.assign(nx_ * ny_, 0);
    v_used_.assign(nx_ * ny_, 0);
    dist_.resize(nx_ * ny_ * 2);
    prev_.resize(nx_ * ny_ * 2);
  }

  const std::vector<Rect>& frames_;
  const RouteOptions& opt_;
  const double m_;
  std::vector<Rect> hard_;  // blocks kept a margin away
  std::vector<double> xs_, ys_;
  std::size_t nx_ = 0, ny_ = 0;
  std::vector<char> free_node_, h_ok_, v_ok_;
  std::vector<int> h_frames_, v_frames_;  // frames a piece crosses
  std::vector<int> h_used_, v_used_;      // lines that took a piece already
  std::vector<double> dist_;
  std::vector<std::int64_t> prev_;
};

// Pieces of different lines on one line, overlapping: spread apart, ordered by where their lines come from and go to, within
// the room the blocks around leave. `level`: the level pieces (same y), else the upright ones (same x).
void spread(std::vector<std::vector<Point>>& out, const std::vector<Rect>& blocks, const RouteOptions& opt, bool level) {
  const double m = opt.margin;
  struct Piece {
    std::size_t wire, k;  // points k and k + 1 of the wire
    double lo, hi, key;
  };
  std::map<long, std::vector<Piece>> on_line;
  for (std::size_t wi = 0; wi < out.size(); ++wi) {
    const auto& p = out[wi];
    // Not the first and the last piece: they attach to the sockets (the pieces next to them turn, so
    // moving those keeps the ends level).
    for (std::size_t k = 1; k + 2 < p.size(); ++k) {
      const auto& a = p[k];
      const auto& b = p[k + 1];
      bool is_level = std::fabs(a.y - b.y) < kEps;
      if (is_level != level) continue;
      double c = level ? a.y : a.x;
      double lo = level ? std::min(a.x, b.x) : std::min(a.y, b.y);
      double hi = level ? std::max(a.x, b.x) : std::max(a.y, b.y);
      double key = level ? (p[k - 1].y + p[k + 2].y) / 2 : (p[k - 1].x + p[k + 2].x) / 2;
      on_line[std::lround(c * 2)].push_back({wi, k, lo, hi, key});
    }
  }
  for (auto& [ckey, pieces] : on_line) {
    std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return std::tie(a.lo, a.wire) < std::tie(b.lo, b.wire); });
    std::size_t first = 0;
    while (first < pieces.size()) {
      std::size_t last = first;
      double hi = pieces[first].hi;
      while (last + 1 < pieces.size() && pieces[last + 1].lo < hi - kEps) hi = std::max(hi, pieces[++last].hi);
      std::vector<Piece> group(pieces.begin() + static_cast<std::ptrdiff_t>(first), pieces.begin() + static_cast<std::ptrdiff_t>(last) + 1);
      first = last + 1;
      if (group.size() < 2) continue;
      double c = static_cast<double>(ckey) / 2.0;
      double lo = group.front().lo;
      double room = 4 * m;  // to the nearest block on either side of the line, along the pieces
      for (const auto& b : blocks) {
        double b_lo = level ? b.x0 : b.y0;
        double b_hi = level ? b.x1 : b.y1;
        if (b_hi < lo || b_lo > hi) continue;
        double before = level ? c - b.y1 : c - b.x1;
        double after = level ? b.y0 - c : b.x0 - c;
        if (before >= 0) room = std::min(room, before);
        if (after >= 0) room = std::min(room, after);
      }
      double span_room = room;
      double n = static_cast<double>(group.size());
      double step = std::min(opt.spacing, 2 * std::max(0.0, span_room - 4) / (n - 1));
      std::stable_sort(group.begin(), group.end(), [](const Piece& a, const Piece& b) { return a.key < b.key; });
      for (std::size_t r = 0; r < group.size(); ++r) {
        double off = (static_cast<double>(r) - (n - 1) / 2) * step;
        auto& p = out[group[r].wire];
        if (level) {
          p[group[r].k].y = c + off;
          p[group[r].k + 1].y = c + off;
        } else {
          p[group[r].k].x = c + off;
          p[group[r].k + 1].x = c + off;
        }
      }
    }
  }
}

}  // namespace

std::vector<std::vector<Point>> route_around(const std::vector<Rect>& blocks, const std::vector<Rect>& frames, const std::vector<Wire>& wires,
                                            const RouteOptions& opt) {
  std::vector<std::vector<Point>> out(wires.size());
  if (wires.empty()) return out;
  Grid grid(blocks, frames, wires, opt);
  for (std::size_t wi = 0; wi < wires.size(); ++wi) out[wi] = grid.route(wires[wi]);
  spread(out, blocks, opt, true);
  spread(out, blocks, opt, false);
  return out;
}

}  // namespace kk::layout
