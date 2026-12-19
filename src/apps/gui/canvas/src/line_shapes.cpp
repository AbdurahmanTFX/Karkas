#include "line_shapes.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace kk::gui {

ImVec2 point_at(const Seg& s, float t) {
  float u = 1 - t;
  return ImVec2(u * u * u * s[0].x + 3 * u * u * t * s[1].x + 3 * u * t * t * s[2].x + t * t * t * s[3].x,
                u * u * u * s[0].y + 3 * u * u * t * s[1].y + 3 * u * t * t * s[2].y + t * t * t * s[3].y);
}

ImVec2 bend_point(ImVec2 a, ImVec2 b, ImVec2 r) {
  ImVec2 d(b.x - a.x, b.y - a.y);
  return ImVec2(a.x + d.x * r.x - d.y * r.y, a.y + d.y * r.x + d.x * r.y);
}

ImVec2 bend_rel(ImVec2 a, ImVec2 b, ImVec2 p) {
  ImVec2 d(b.x - a.x, b.y - a.y);
  float l2 = d.x * d.x + d.y * d.y;
  if (l2 < 1e-3f) return ImVec2(0.5f, 0.0f);
  ImVec2 r(p.x - a.x, p.y - a.y);
  return ImVec2((r.x * d.x + r.y * d.y) / l2, (r.y * d.x - r.x * d.y) / l2);
}

float segment_distance(ImVec2 p, ImVec2 a, ImVec2 b) {
  ImVec2 ab(b.x - a.x, b.y - a.y);
  float l2 = ab.x * ab.x + ab.y * ab.y;
  float t = l2 > 0 ? std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / l2, 0.0f, 1.0f) : 0.0f;
  return std::hypot(p.x - (a.x + ab.x * t), p.y - (a.y + ab.y * t));
}

float ease(ImVec2 a, ImVec2 b, float strength) {
  float half = std::hypot(b.x - a.x, b.y - a.y) * 0.5f;
  return half < strength ? strength * std::sin(IM_PI * 0.5f * half / strength) : strength;
}

void spline(const std::vector<ImVec2>& q, ImVec2 da, ImVec2 db, float strength, std::vector<Seg>& out) {
  out.clear();
  if (q.size() == 2) {
    float e = ease(q[0], q[1], strength);
    out.push_back({q[0], ImVec2(q[0].x + da.x * e, q[0].y + da.y * e), ImVec2(q[1].x + db.x * e, q[1].y + db.y * e), q[1]});
    return;
  }
  // Through every point (Catmull-Rom); the ends leave and enter along their sockets.
  for (std::size_t i = 0; i + 1 < q.size(); ++i) {
    ImVec2 p0 = q[i];
    ImVec2 p3 = q[i + 1];
    float e = std::min(strength, std::hypot(p3.x - p0.x, p3.y - p0.y) * 0.5f);
    ImVec2 c1 = i == 0 ? ImVec2(p0.x + da.x * e, p0.y + da.y * e)
                       : ImVec2(p0.x + (q[i + 1].x - q[i - 1].x) / 6.0f, p0.y + (q[i + 1].y - q[i - 1].y) / 6.0f);
    ImVec2 c2 = i + 2 == q.size() ? ImVec2(p3.x + db.x * e, p3.y + db.y * e)
                                  : ImVec2(p3.x - (q[i + 2].x - q[i].x) / 6.0f, p3.y - (q[i + 2].y - q[i].y) / 6.0f);
    out.push_back({p0, c1, c2, p3});
  }
}

void rounded(const std::vector<ImVec2>& pts, std::vector<Seg>& out) {
  out.clear();
  std::vector<ImVec2> clean;  // no repeated points, no corner on a straight piece
  for (const auto& p : pts) {
    if (!clean.empty() && std::fabs(clean.back().x - p.x) < 0.01f && std::fabs(clean.back().y - p.y) < 0.01f) continue;
    if (clean.size() >= 2) {
      ImVec2 u = clean[clean.size() - 2];
      ImVec2 v = clean.back();
      if ((std::fabs(u.x - v.x) < 0.01f && std::fabs(v.x - p.x) < 0.01f) || (std::fabs(u.y - v.y) < 0.01f && std::fabs(v.y - p.y) < 0.01f)) {
        clean.back() = p;
        continue;
      }
    }
    clean.push_back(p);
  }
  if (clean.size() < 2) return;
  auto line = [&](ImVec2 s0, ImVec2 e) {
    float len = std::hypot(e.x - s0.x, e.y - s0.y);
    int n = std::max(1, static_cast<int>(std::ceil(len / 60.0f)));  // pieces of about equal length (for the flow arrows)
    for (int k = 0; k < n; ++k) {
      float t0 = static_cast<float>(k) / static_cast<float>(n);
      float t1 = static_cast<float>(k + 1) / static_cast<float>(n);
      ImVec2 p0(s0.x + (e.x - s0.x) * t0, s0.y + (e.y - s0.y) * t0);
      ImVec2 p3(s0.x + (e.x - s0.x) * t1, s0.y + (e.y - s0.y) * t1);
      out.push_back({p0, ImVec2(p0.x + (p3.x - p0.x) / 3, p0.y + (p3.y - p0.y) / 3), ImVec2(p0.x + (p3.x - p0.x) * 2 / 3, p0.y + (p3.y - p0.y) * 2 / 3), p3});
    }
  };
  ImVec2 cur = clean.front();
  for (std::size_t i = 1; i + 1 < clean.size(); ++i) {
    ImVec2 p = clean[i];
    ImVec2 din(p.x - clean[i - 1].x, p.y - clean[i - 1].y);
    ImVec2 dout(clean[i + 1].x - p.x, clean[i + 1].y - p.y);
    float lin = std::hypot(din.x, din.y);
    float lout = std::hypot(dout.x, dout.y);
    if (lin < 0.01f || lout < 0.01f) continue;
    din = ImVec2(din.x / lin, din.y / lin);
    dout = ImVec2(dout.x / lout, dout.y / lout);
    float r = std::min({12.0f, lin / 2, lout / 2});
    ImVec2 s0(p.x - din.x * r, p.y - din.y * r);
    ImVec2 s1(p.x + dout.x * r, p.y + dout.y * r);
    line(cur, s0);
    constexpr float kKappa = 0.5523f;  // a quarter circle as a cubic
    out.push_back({s0, ImVec2(s0.x + din.x * r * kKappa, s0.y + din.y * r * kKappa), ImVec2(s1.x - dout.x * r * kKappa, s1.y - dout.y * r * kKappa), s1});
    cur = s1;
  }
  line(cur, clean.back());
}

bool ortho_path(const std::vector<ImVec2>& q, std::vector<Seg>& out) {
  out.clear();
  if (q.size() < 3) return false;
  const ImVec2 a = q.front();
  const ImVec2 b = q.back();
  std::vector<ImVec2> c(q.begin() + 1, q.end() - 1);
  if (c.size() == 1) {
    c = {ImVec2(c[0].x, a.y), ImVec2(c[0].x, b.y)};
  } else {
    c.front().y = a.y;
    c.back().y = b.y;
  }
  std::vector<ImVec2> pts{a};
  for (const auto& p : c) pts.push_back(p);
  pts.push_back(b);
  for (std::size_t i = 1; i + 2 < pts.size(); ++i) {
    if (std::fabs(pts[i].x - pts[i + 1].x) > 0.75f && std::fabs(pts[i].y - pts[i + 1].y) > 0.75f) return false;
  }
  rounded(pts, out);
  return true;
}

bool square_path(const std::vector<ImVec2>& q, ImVec2 da, ImVec2 db, std::vector<Seg>& out, Mids& mids) {
  out.clear();
  mids.clear();
  if (q.size() < 2) return false;
  const bool across = std::fabs(da.x) >= std::fabs(da.y);  // leaves level (else upright)
  const bool end_across = std::fabs(db.x) >= std::fabs(db.y);
  std::vector<ImVec2> pts{q.front()};
  std::vector<std::size_t> start{0};  // where each stretch between two points begins in pts
  ImVec2 cur = q.front();
  for (std::size_t k = 1; k < q.size(); ++k) {
    ImVec2 to = q[k];
    if (k + 1 < q.size()) {
      pts.push_back(across ? ImVec2(to.x, cur.y) : ImVec2(cur.x, to.y));
      pts.push_back(to);
      cur = to;
      start.push_back(pts.size() - 1);
      continue;
    }
    if (across == end_across) {
      if (across) {
        float mx = (cur.x + to.x) / 2;
        pts.push_back(ImVec2(mx, cur.y));
        pts.push_back(ImVec2(mx, to.y));
      } else {
        float my = (cur.y + to.y) / 2;
        pts.push_back(ImVec2(cur.x, my));
        pts.push_back(ImVec2(to.x, my));
      }
    } else {
      pts.push_back(across ? ImVec2(to.x, cur.y) : ImVec2(cur.x, to.y));
    }
    pts.push_back(to);
  }
  start.push_back(pts.size() - 1);
  for (std::size_t k = 0; k + 1 < start.size(); ++k) {
    float best = -1;
    ImVec2 at_mid = pts[start[k]];
    for (std::size_t i = start[k]; i < start[k + 1]; ++i) {
      float l = std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y);
      if (l > best) {
        best = l;
        at_mid = ImVec2((pts[i].x + pts[i + 1].x) / 2, (pts[i].y + pts[i + 1].y) / 2);
      }
    }
    mids.emplace_back(at_mid, k);
  }
  rounded(pts, out);
  return !out.empty();
}

}  // namespace kk::gui
